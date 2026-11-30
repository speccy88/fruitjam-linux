/* SPDX-License-Identifier: MIT */
/* One process monitors carrier and accepts one Dropbear session at a time. */
#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <net/route.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define TOOLS "/usr/libexec/fruitjam/busybox"
#define STORE "/mnt/sd/fruitjam/"
#define SSHDIR "/run/dropbear"
#define HOSTKEY STORE "host_ed25519"
static volatile sig_atomic_t stopping;

static void stop(int sig)
{
	(void)sig;
	stopping = 1;
}

static long seconds(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return now.tv_sec;
}

static pid_t launch(char *const args[], int client)
{
	pid_t pid = vfork();
	if (pid == 0) {
		if (client >= 0 && (dup2(client, 0) < 0 || dup2(client, 1) < 0))
			_exit(126);
		execv(args[0], args);
		_exit(127);
	}
	if (pid < 0)
		perror(args[0]);
	return pid;
}

static int carrier(void)
{
	int fd = open("/sys/class/net/wlan0/carrier", O_RDONLY);
	char ch = 0;
	if (fd >= 0) {
		if (read(fd, &ch, 1) != 1)
			ch = 0;
		close(fd);
	}
	return ch == '1';
}

static int has_ipv4(int sock)
{
	struct ifreq req = { .ifr_name = "wlan0" };
	if (ioctl(sock, SIOCGIFADDR, &req) < 0)
		return 0;
	return ((struct sockaddr_in *)&req.ifr_addr)->sin_addr.s_addr != 0;
}

static int configure_lease(const char *event)
{
	const char *iface = getenv("interface"), *ip = getenv("ip"), *mask = getenv("subnet");
	int bound = !strcmp(event, "bound") || !strcmp(event, "renew");
	struct sockaddr_in address = { .sin_family = AF_INET };
	struct ifreq req = { .ifr_name = "wlan0" };
	struct rtentry route = { .rt_dev = req.ifr_name, .rt_flags = RTF_UP | RTF_GATEWAY };
	if (!iface || strcmp(iface, "wlan0"))
		return 1;
	if (!bound && strcmp(event, "deconfig"))
		return 0;
	if (bound && (!ip || inet_pton(AF_INET, ip, &address.sin_addr) != 1))
		return 1;
	memcpy(&req.ifr_addr, &address, sizeof(address));
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0 || ioctl(fd, SIOCSIFADDR, &req) < 0)
		return 1;
	if (bound) {
		if (inet_pton(AF_INET, mask ? mask : "255.255.255.0", &address.sin_addr) != 1)
			return 1;
		memcpy(&req.ifr_netmask, &address, sizeof(address));
		if (ioctl(fd, SIOCSIFNETMASK, &req) < 0)
			return 1;
	}
	route.rt_dst.sa_family = route.rt_genmask.sa_family = route.rt_gateway.sa_family = AF_INET;
	ioctl(fd, SIOCDELRT, &route);
	char *gateway = getenv("router");
	if (bound && gateway && (gateway = strtok(gateway, " ")) != NULL) {
		if (inet_pton(AF_INET, gateway, &address.sin_addr) != 1)
			return 1;
		memcpy(&route.rt_gateway, &address, sizeof(address));
		if (ioctl(fd, SIOCADDRT, &route) < 0 && errno != EEXIST)
			return 1;
	}
	close(fd);
	FILE *resolv = fopen("/run/resolv.new", "w");
	if (!resolv)
		return 1;
	char *dns = getenv("dns");
	if (bound && dns)
		for (char *s = strtok(dns, " "); s; s = strtok(NULL, " "))
			if (inet_pton(AF_INET, s, &address.sin_addr) == 1)
				fprintf(resolv, "nameserver %s\n", s);
	if (fclose(resolv) || rename("/run/resolv.new", "/run/resolv.conf"))
		return 1;
	return 0;
}

/* Copy just the public key off VFAT. Dropbear checks UNIX directory modes. */
static int authorize(void)
{
	char key[768];
	FILE *in, *out;
	if (mkdir(SSHDIR, 0700) < 0 && errno != EEXIST)
		return -1;
	if (chmod(SSHDIR, 0700) < 0)
		return -1;
	in = fopen(STORE "windows.pub", "r");
	if (!in)
		return -1;
	int ok = fgets(key, sizeof(key), in) && !strncmp(key, "ssh-ed25519 ", 12)
	         && strchr(key, '\n') && !ferror(in);
	fclose(in);
	if (!ok)
		return -1;
	out = fopen(SSHDIR "/authorized_keys.new", "w");
	if (!out)
		return -1;
	ok = fputs(key, out) >= 0;
	if (fclose(out) != 0 || !ok)
		return -1;
	return rename(SSHDIR "/authorized_keys.new", SSHDIR "/authorized_keys");
}

int main(int argc, char **argv)
{
	if (argc == 2)
		return configure_lease(argv[1]);
	char *const join[] = { "/usr/bin/fruitjam-wifi", "join", NULL };
	char *const mount_sd[] = { "/usr/bin/fruitjam-services", "init", NULL };
	char *const lease[] = { TOOLS, "udhcpc", "-f", "-i", "wlan0", "-s",
		"/usr/sbin/fruitjam-networkd", "-x", "hostname:fruitjam", NULL };
	char *const clock[] = { TOOLS, "ntpd", "-n", "-q", "-p", "pool.ntp.org", NULL };
	char *const keygen[] = { "/usr/bin/dropbearkey", "-t", "ed25519", "-f", HOSTKEY ".new", NULL };
	char *const ssh[] = { "/usr/sbin/dropbear", "-i", "-E", "-r", HOSTKEY,
		"-D", SSHDIR, "-W", "8192", "-K", "15", NULL };
	struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(22) };
	pid_t media = 0, association = 0, dhcp = 0, ntp = 0, hostkey = 0, session = 0, child;
	long next_join = 0, next_clock = 0, next_key = 0, next_lease = 0;
	long next_log_check = 0;
	int sock, status, authorized = 0, one = 1;
	const int tcp_timeout_ms = 30000;

	umask(077);
	int log_flags = fcntl(STDERR_FILENO, F_GETFL);
	if (log_flags >= 0)
		fcntl(STDERR_FILENO, F_SETFL, log_flags | O_APPEND);
	if (sethostname("fruitjam", sizeof("fruitjam") - 1) < 0)
		perror("fruitjam-networkd: hostname");
	signal(SIGINT, stop);
	signal(SIGTERM, stop);
	sock = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (sock < 0 || setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) < 0 ||
	    setsockopt(sock, IPPROTO_TCP, TCP_USER_TIMEOUT, &tcp_timeout_ms, sizeof(tcp_timeout_ms)) < 0 ||
	    bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(sock, 2) < 0) {
		perror("fruitjam-networkd: port 22");
		return 1;
	}
	while (!stopping) {
		long now = seconds();
		int up = carrier();
		if (now >= next_log_check) {
			struct stat st;
			next_log_check = now + 30;
			if (fstat(STDERR_FILENO, &st) == 0 && S_ISREG(st.st_mode) &&
			    st.st_size > 32 * 1024)
				ftruncate(STDERR_FILENO, 0);
		}
		while ((child = waitpid(-1, &status, WNOHANG)) > 0) {
			if (child == media) media = 0;
			if (child == association) association = 0;
			if (child == dhcp) dhcp = 0;
			if (child == session) session = 0;
			if (child == ntp) {
				ntp = 0;
				next_clock = now + (WIFEXITED(status) && !WEXITSTATUS(status) ? 86400 : 60);
			}
			if (child == hostkey) {
				hostkey = 0;
				if (WIFEXITED(status) && !WEXITSTATUS(status))
					rename(HOSTKEY ".new", HOSTKEY);
			}
		}
		if (!authorized && now >= next_key) {
			next_key = now + 10;
			struct stat root, sd;
			if (media <= 0 && access("/dev/mmcblk0p1", F_OK) == 0 &&
			    stat("/", &root) == 0 && stat("/mnt/sd", &sd) == 0 &&
			    root.st_dev == sd.st_dev)
				media = launch(mount_sd, -1);
			if (authorize() == 0) {
				if (access(HOSTKEY, R_OK) == 0)
					authorized = 1;
				else if (hostkey <= 0 && errno == ENOENT) {
					unlink(HOSTKEY ".new");
					hostkey = launch(keygen, -1);
				}
			}
		}
		if (!up && dhcp > 0)
			kill(dhcp, SIGTERM);
		if (!up && association <= 0 && now >= next_join && access(STORE "wifi.conf", R_OK) == 0) {
			next_join = now + 15;
			association = launch(join, -1);
		}
		if (up && dhcp <= 0 && now >= next_lease) {
			next_lease = now + 5;
			dhcp = launch(lease, -1);
		}
		if (up && ntp <= 0 && now >= next_clock && has_ipv4(sock)) {
			next_clock = now + 60;
			ntp = launch(clock, -1);
		}
		struct pollfd pfd = { .fd = authorized && session <= 0 ? sock : -1, .events = POLLIN };
		if (poll(&pfd, 1, 1000) > 0 && (pfd.revents & POLLIN)) {
			int fd = accept(sock, NULL, NULL);
			if (fd >= 0) {
				fcntl(fd, F_SETFD, FD_CLOEXEC);
				if (authorized && session <= 0 && authorize() == 0)
					session = launch(ssh, fd);
				close(fd);
			}
		}
	}
	pid_t children[] = { media, association, dhcp, ntp, hostkey, session };
	for (unsigned i = 0; i < sizeof(children) / sizeof(children[0]); ++i)
		if (children[i] > 0)
			kill(children[i], SIGTERM);
	close(sock);
	return 0;
}
