// SPDX-License-Identifier: MIT
/*
 * Tiny HTTP/CGI server for Fruit Jam Linux.
 *
 * BusyBox httpd is useful, but the flat binary can require a larger
 * contiguous allocation than is available while AirLift services are resident.
 * This helper serves user web files from /mnt/sd/www, the built-in hardware
 * playground from /www at /playground, and the two Fruit Jam CGI endpoints
 * needed by local wget tests.
 */

#define _DEFAULT_SOURCE

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/reboot.h>
#include <sys/syscall.h>
#else
#define LINUX_REBOOT_MAGIC1 0xfee1dead
#define LINUX_REBOOT_MAGIC2 672274793
#define LINUX_REBOOT_CMD_RESTART2 0xa1b2c3d4
#define SYS_reboot (-1)
#endif

#define DEFAULT_PORT 80
#ifndef PLAYGROUND_ROOT
#define PLAYGROUND_ROOT "/www"
#endif
#ifndef SD_WEB_ROOT
#define SD_WEB_ROOT "/mnt/sd/www"
#endif
#ifndef PLAYGROUND_PREFIX
#define PLAYGROUND_PREFIX "/playground"
#endif
#define PLAYGROUND_CGI PLAYGROUND_ROOT "/cgi-bin/fruitjam.cgi"
#define ENV_CGI PLAYGROUND_ROOT "/cgi-bin/env.cgi"

static int write_all(int fd, const char *buf, size_t len)
{
	while (len) {
		ssize_t done = write(fd, buf, len);

		if (done < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (done == 0) {
			errno = EIO;
			return -1;
		}
		buf += done;
		len -= (size_t)done;
	}
	return 0;
}

static int write_str(int fd, const char *s)
{
	return write_all(fd, s, strlen(s));
}

static void send_error(int fd, int code, const char *text)
{
	char buf[160];
	int n = snprintf(buf, sizeof(buf),
			 "HTTP/1.0 %d %s\r\n"
			 "Content-Type: text/plain\r\n"
			 "Connection: close\r\n"
			 "\r\n"
			 "%d %s\n",
			 code, text, code, text);

	if (n > 0)
		(void)write_all(fd, buf, (size_t)n);
}

static const char *content_type(const char *path)
{
	const char *dot = strrchr(path, '.');

	if (!dot)
		return "application/octet-stream";
	if (!strcmp(dot, ".html") || !strcmp(dot, ".htm"))
		return "text/html";
	if (!strcmp(dot, ".css"))
		return "text/css";
	if (!strcmp(dot, ".js"))
		return "application/javascript";
	if (!strcmp(dot, ".txt"))
		return "text/plain";
	return "application/octet-stream";
}

static int serve_file_root(int fd, const char *root, const char *path)
{
	char full[220];
	char header[192];
	char buf[384];
	struct stat st;
	int in;
	int n;

	if (strstr(path, "..")) {
		send_error(fd, 403, "Forbidden");
		return 1;
	}
	if (!strcmp(path, "/"))
		path = "/index.html";
	if (snprintf(full, sizeof(full), "%s%s", root, path) >= (int)sizeof(full)) {
		send_error(fd, 414, "URI Too Long");
		return 1;
	}
	in = open(full, O_RDONLY);
	if (in < 0) {
		send_error(fd, 404, "Not Found");
		return 1;
	}
	if (fstat(in, &st) < 0)
		st.st_size = -1;
	n = snprintf(header, sizeof(header),
		     "HTTP/1.0 200 OK\r\n"
		     "Content-Type: %s\r\n"
		     "Cache-Control: no-store\r\n"
		     "Connection: close\r\n",
		     content_type(full));
	if (n > 0)
		(void)write_all(fd, header, (size_t)n);
	if (st.st_size >= 0) {
		n = snprintf(header, sizeof(header), "Content-Length: %ld\r\n",
			     (long)st.st_size);
		if (n > 0)
			(void)write_all(fd, header, (size_t)n);
	}
	(void)write_str(fd, "\r\n");

	for (;;) {
		ssize_t got = read(in, buf, sizeof(buf));

		if (got < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (got == 0)
			break;
		if (write_all(fd, buf, (size_t)got) < 0)
			break;
	}
	close(in);
	return 0;
}

static int serve_file(int fd, const char *target)
{
	const char *path = target;
	const char *root = SD_WEB_ROOT;

	if (!strcmp(target, PLAYGROUND_PREFIX)) {
		root = PLAYGROUND_ROOT;
		path = "/";
	} else if (!strncmp(target, PLAYGROUND_PREFIX "/", strlen(PLAYGROUND_PREFIX) + 1)) {
		root = PLAYGROUND_ROOT;
		path = target + strlen(PLAYGROUND_PREFIX);
	}
	return serve_file_root(fd, root, path);
}

static int serve_cgi(int fd, const char *script, const char *method,
		     const char *query, const char *proto,
		     const char *remote_addr, unsigned int remote_port, int lan_playground)
{
	char remote_port_text[16];
	pid_t pid;
	int status;

	snprintf(remote_port_text, sizeof(remote_port_text), "%u", remote_port);
	setenv("REQUEST_METHOD", method, 1);
	setenv("QUERY_STRING", query ? query : "", 1);
	setenv("REMOTE_ADDR", remote_addr ? remote_addr : "127.0.0.1", 1);
	setenv("REMOTE_PORT", remote_port_text, 1);
	setenv("SERVER_PROTOCOL", proto && proto[0] ? proto : "HTTP/1.0", 1);
	setenv("PATH", "/sbin:/usr/sbin:/bin:/usr/bin", 1);
	if (setenv("FRUITJAM_PLAYGROUND_LAN", lan_playground ? "1" : "0", 1) < 0) {
		send_error(fd, 500, "CGI setup failed");
		return 1;
	}

	if (write_str(fd, "HTTP/1.0 200 OK\r\n") < 0)
		return 1;
	if (lan_playground && write_str(fd, "X-Fruit-Jam-Playground: lan\r\n") < 0)
		return 1;

	pid = vfork();
	if (pid < 0) {
		send_error(fd, 500, "CGI vfork failed");
		return 1;
	}
	if (pid == 0) {
		dup2(fd, STDOUT_FILENO);
		dup2(fd, STDERR_FILENO);
		execl(script, script, (char *)NULL);
		_exit(127);
	}
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR)
			return 1;
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

static int query_has_bootsel_action(const char *query)
{
	const char *p = query;

	while (p && *p) {
		const char *next = strchr(p, '&');
		size_t len = next ? (size_t)(next - p) : strlen(p);

		if (len == strlen("action=bootsel") &&
		    !strncmp(p, "action=bootsel", len))
			return 1;
		if (!next)
			break;
		p = next + 1;
	}
	return 0;
}

static int reboot_bootsel_after_delay(unsigned int delay_ms)
{
	if (delay_ms)
		usleep(delay_ms * 1000u);
	sync();
	return syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
		       LINUX_REBOOT_CMD_RESTART2, "bootsel");
}

static int serve_direct_bootsel(int fd)
{
	static const char body[] =
		"{\"ok\":true,\"accepted\":true,\"verified\":false,"
		"\"source\":\"direct-httpd\","
		"\"message\":\"BOOTSEL request accepted; verify from host with picotool info -a\"}\n";
	char header[192];
	int n;
	int ret = 0;

	n = snprintf(header, sizeof(header),
		     "HTTP/1.0 200 OK\r\n"
		     "Content-Type: application/json\r\n"
		     "Cache-Control: no-store\r\n"
		     "Connection: close\r\n"
		     "Content-Length: %lu\r\n"
		     "\r\n",
		     (unsigned long)strlen(body));
	if (n < 0 || n >= (int)sizeof(header) ||
	    write_all(fd, header, (size_t)n) < 0 ||
	    write_all(fd, body, strlen(body)) < 0) {
		ret = 1;
	}
	(void)shutdown(fd, SHUT_WR);
	if (reboot_bootsel_after_delay(1200) < 0)
		fprintf(stderr, "fruitjam-httpd: reboot bootsel: %s\n",
			strerror(errno));
	return ret;
}

static int read_request(int fd, char *buf, size_t len)
{
	size_t used = 0;

	while (used + 1 < len) {
		ssize_t got = read(fd, buf + used, len - 1 - used);

		if (got < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (got == 0)
			break;
		used += (size_t)got;
		buf[used] = '\0';
		if (strstr(buf, "\r\n\r\n") || strstr(buf, "\n\n"))
			return 0;
	}
	buf[used] = '\0';
	return used ? 0 : -1;
}

/* Require the browser's same-origin fetch header for LAN hardware requests. */
static int playground_request(const char *request)
{
	static const char header[] = "X-Fruit-Jam-Playground: 1";
	const char *line = strchr(request, '\n');

	while (line) {
		const char *end;
		size_t len;

		line++;
		end = strchr(line, '\n');
		if (!end)
			break;
		len = (size_t)(end - line);
		if (len && end[-1] == '\r')
			len--;
		if (!len)
			break;
		if (len == sizeof(header) - 1 && !strncasecmp(line, header, len))
			return 1;
		line = end;
	}
	return 0;
}

static void serve_client(int client)
{
	struct sockaddr_in peer;
	socklen_t peer_len = sizeof(peer);
	char remote_addr[32] = "127.0.0.1";
	unsigned int remote_port = 0;
	char req[1024];
	char method[8];
	char target[192];
	char proto[16];
	char *query;
	struct sockaddr_in local;
	socklen_t local_len = sizeof(local);
	int loopback = getsockname(client, (struct sockaddr *)&local, &local_len) == 0 &&
		       (ntohl(local.sin_addr.s_addr) >> 24) == 127;

	if (getpeername(client, (struct sockaddr *)&peer, &peer_len) == 0) {
		const char *addr = inet_ntoa(peer.sin_addr);

		if (addr)
			snprintf(remote_addr, sizeof(remote_addr), "%s", addr);
		remote_port = ntohs(peer.sin_port);
	}
	if (read_request(client, req, sizeof(req)) < 0)
		return;
	method[0] = target[0] = proto[0] = '\0';
	if (sscanf(req, "%7s %191s %15s", method, target, proto) < 2) {
		send_error(client, 400, "Bad Request");
		return;
	}
	if (strcmp(method, "GET")) {
		send_error(client, 405, "Method Not Allowed");
		return;
	}

	query = strchr(target, '?');
	if (query)
		*query++ = '\0';
	else
		query = "";

	if (!loopback) {
		if (!strcmp(target, "/cgi-bin/fruitjam.cgi") && playground_request(req))
			(void)serve_cgi(client, PLAYGROUND_CGI, method, query, proto,
					remote_addr, remote_port, 1);
		else if (!strcmp(target, PLAYGROUND_PREFIX) || !strcmp(target, PLAYGROUND_PREFIX "/") ||
			 !strcmp(target, PLAYGROUND_PREFIX "/index.html"))
			(void)serve_file_root(client, PLAYGROUND_ROOT, "/index.html");
		else if (target[0] != '/' || !strncmp(target, "/cgi-bin/", 9))
			send_error(client, 404, "Not Found");
		else
			(void)serve_file_root(client, SD_WEB_ROOT, target);
		return;
	}

	if (!strcmp(target, "/cgi-bin/env.cgi")) {
		(void)serve_cgi(client, ENV_CGI, method, query, proto,
				remote_addr, remote_port, 0);
	} else if (!strcmp(target, "/cgi-bin/fruitjam.cgi")) {
		if (query_has_bootsel_action(query))
			(void)serve_direct_bootsel(client);
		else
			(void)serve_cgi(client, PLAYGROUND_CGI, method,
					query, proto, remote_addr, remote_port, 0);
	} else {
		(void)serve_file(client, target);
	}
}

int main(int argc, char **argv)
{
	struct sockaddr_in addr;
	int port = DEFAULT_PORT;
	int one = 1;
	int srv;
	int lan = argc == 3 && !strcmp(argv[2], "--lan");
	if (argc > 2 && !lan)
		return 2;

	if (argc > 1) {
		char *end;
		long value = strtol(argv[1], &end, 10);

		if (!argv[1][0] || *end || value <= 0 || value > 65535) {
			fprintf(stderr, "usage: fruitjam-httpd [port]\n");
			return 1;
		}
		port = (int)value;
	}

	signal(SIGPIPE, SIG_IGN);
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(lan ? INADDR_ANY : INADDR_LOOPBACK);
	addr.sin_port = htons((uint16_t)port);

	srv = socket(AF_INET, SOCK_STREAM, 0);
	if (srv < 0) {
		perror("fruitjam-httpd: socket");
		return 1;
	}
	setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		if (errno == EADDRINUSE) {
			close(srv);
			return 0;
		}
		perror("fruitjam-httpd: bind");
		close(srv);
		return 1;
	}
	if (listen(srv, 2) < 0) {
		perror("fruitjam-httpd: listen");
		close(srv);
		return 1;
	}

	for (;;) {
		int client = accept(srv, NULL, NULL);

		if (client < 0) {
			if (errno == EINTR)
				continue;
			perror("fruitjam-httpd: accept");
			break;
		}
		struct timeval limit = { .tv_sec = 5 };
		setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
		setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
		serve_client(client);
		close(client);
	}
	close(srv);
	return 1;
}
