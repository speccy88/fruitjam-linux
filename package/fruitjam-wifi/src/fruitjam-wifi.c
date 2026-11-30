// SPDX-License-Identifier: MIT
/* ESP-Hosted station control. The kernel transports Ethernet independently
 * of this short-lived program. RPC numbers/fields are from v3.1.0 rpc_v2.proto.
 */
#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include "fruitjam_wifi.h"

enum {
	GET_MAC = 257, SET_MODE = 260, WIFI_INIT = 278, WIFI_START = 280,
	CONNECT = 282, DISCONNECT = 283, SET_CONFIG = 284, SCAN = 286,
	AP_COUNT = 288, CLEAR_APS = 290, ASSOCIATED_AP = 294, GET_FW = 350, NEXT_AP = 351,
};

struct bytes { const uint8_t *p; size_t n; };
struct buffer { uint8_t data[256]; size_t n; int overflow; };
struct field { unsigned tag; uint64_t number; struct bytes bytes; };
static struct fj_wifi_rpc packet;
static uint32_t uid;
static int sock;

static int control(int cmd, void *arg)
{
	struct ifreq req = {0};
	strcpy(req.ifr_name, "wlan0");
	req.ifr_data = arg;
	if (ioctl(sock, cmd, &req) < 0) {
		perror("wlan0");
		return -1;
	}
	return 0;
}

static void append(struct buffer *b, const void *p, size_t n)
{
	if (n > sizeof(b->data) - b->n) {
		b->overflow = 1;
		return;
	}
	if (n)
		memcpy(b->data + b->n, p, n);
	b->n += n;
}

static void varint(struct buffer *b, uint32_t value)
{
	do {
		uint8_t byte = value & 127;
		value >>= 7;
		if (value)
			byte |= 128;
		append(b, &byte, 1);
	} while (value);
}

static void integer(struct buffer *b, unsigned field, uint32_t value)
{
	varint(b, field << 3);
	varint(b, value);
}

static void binary(struct buffer *b, unsigned field, const void *p, size_t n)
{
	varint(b, field << 3 | 2);
	varint(b, n);
	append(b, p, n);
}

static int getint(struct bytes *b, uint64_t *value)
{
	unsigned shift;
	*value = 0;
	for (shift = 0; shift < 64 && b->n; shift += 7) {
		uint8_t byte = *b->p++;
		b->n--;
		if (shift == 63 && byte > 1)
			return -1;
		*value |= (uint64_t)(byte & 127) << shift;
		if (!(byte & 128))
			return 0;
	}
	return -1;
}

static int next_field(struct bytes *b, struct field *f)
{
	uint64_t key, n;
	memset(f, 0, sizeof(*f));
	if (!b->n)
		return 0;
	if (getint(b, &key) || !(key >> 3))
		return -1;
	f->tag = key >> 3;
	switch (key & 7) {
	case 0:
		return getint(b, &f->number) ? -1 : 1;
	case 2:
		if (getint(b, &n) || n > b->n)
			return -1;
		f->bytes.p = b->p;
		f->bytes.n = n;
		break;
	case 5: n = 4; break;
	case 1: n = 8; break;
	default: return -1;
	}
	if (n > b->n)
		return -1;
	b->p += n;
	b->n -= n;
	return 1;
}

static struct field find(struct bytes in, unsigned tag)
{
	struct field f;
	while (next_field(&in, &f) == 1)
		if (f.tag == tag)
			return f;
	return (struct field){0};
}

static int request(unsigned id, const struct buffer *body, struct bytes *answer)
{
	struct buffer msg = {0};
	struct bytes response, payload;
	int code;
	if (++uid == 0)
		uid++;
	integer(&msg, 1, 1);
	integer(&msg, 2, id);
	integer(&msg, 3, uid);
	binary(&msg, id, body ? body->data : NULL, body ? body->n : 0);
	if (msg.overflow || (body && body->overflow))
		return -1;
	packet.uid = uid;
	packet.length = msg.n;
	memcpy(packet.data, msg.data, msg.n);
	if (control(FJ_WIFI_RPC, &packet)) {
		fprintf(stderr, "ESP-Hosted RPC %u failed\n", id);
		return -1;
	}
	response = (struct bytes){packet.data, packet.length};
	payload = find(response, id + 256).bytes;
	if (find(response, 1).number != 2 || find(response, 2).number != id + 256 ||
	    find(response, 3).number != uid || !payload.p) {
		fprintf(stderr, "invalid response to RPC %u\n", id);
		return -1;
	}
	code = (int32_t)find(payload, id == GET_MAC ? 2 : 1).number;
	if (code) {
		fprintf(stderr, "ESP-Hosted RPC %u returned %#x\n", id, (unsigned)code);
		return -1;
	}
	if (answer)
		*answer = payload;
	return 0;
}

static int configure_netdev(void)
{
	struct ifreq req = {0};
	struct bytes mac, response;
	if (request(GET_MAC, NULL, &response))
		return -1;
	mac = find(response, 1).bytes;
	if (mac.n != 6)
		return -1;
	strcpy(req.ifr_name, "wlan0");
	if (ioctl(sock, SIOCGIFHWADDR, &req))
		goto fail;
	if (memcmp(mac.p, req.ifr_hwaddr.sa_data, 6)) {
		if (ioctl(sock, SIOCGIFFLAGS, &req))
			goto fail;
		if (req.ifr_flags & IFF_UP) {
			req.ifr_flags &= ~IFF_UP;
			if (ioctl(sock, SIOCSIFFLAGS, &req))
				goto fail;
		}
		req.ifr_hwaddr.sa_family = ARPHRD_ETHER;
		memcpy(req.ifr_hwaddr.sa_data, mac.p, 6);
		if (ioctl(sock, SIOCSIFHWADDR, &req))
			goto fail;
	}
	if (ioctl(sock, SIOCGIFFLAGS, &req))
		goto fail;
	if (!(req.ifr_flags & IFF_UP)) {
		req.ifr_flags |= IFF_UP;
		if (ioctl(sock, SIOCSIFFLAGS, &req))
			goto fail;
	}
	return 0;
fail:
	perror("set wlan0 hardware address/flags");
	return -1;
}

static int start_station(struct fj_wifi_state *s)
{
	static const struct {unsigned field, value;} cfg[] = {
		{1,10}, {2,32}, {3,1}, {5,32}, {8,1}, {9,1}, {11,1},
		{13,6}, {15,752}, {16,32}, {19,7}, {20,0x1f2f3f4f},
		{22,5}, {23,3},
	};
	struct buffer init = {0}, arg = {0}, mode = {0};
	unsigned i;
	if (!s->started) {
		for (i = 0; i < sizeof(cfg)/sizeof(cfg[0]); i++)
			integer(&init, cfg[i].field, cfg[i].value);
		binary(&arg, 1, init.data, init.n);
		integer(&mode, 1, 1);
		if (request(WIFI_INIT, &arg, NULL) || request(SET_MODE, &mode, NULL) ||
		    request(WIFI_START, NULL, NULL))
			return -1;
	}
	if (configure_netdev())
		return -1;
	return control(FJ_WIFI_STARTED, &s->generation);
}

static int scan(void)
{
	struct buffer blocking = {0};
	struct bytes result, ap, name;
	unsigned count, i;
	int rc = 0;
	integer(&blocking, 2, 1);
	if (request(SCAN, &blocking, NULL) || request(AP_COUNT, NULL, &result))
		return -1;
	count = find(result, 2).number;
	printf("%u access points\n", count);
	for (i = 0; i < count; i++) {
		if (request(NEXT_AP, NULL, &result)) {
			rc = -1;
			break;
		}
		ap = find(result, 2).bytes;
		name = find(ap, 2).bytes;
		printf("%4d dBm ch %-2u ", (int32_t)find(ap, 5).number,
		       (unsigned)find(ap, 3).number);
		for (size_t j = 0; j < name.n && name.p[j]; j++)
			putchar(name.p[j] >= 32 && name.p[j] < 127 ? name.p[j] : '?');
		putchar('\n');
	}
	return request(CLEAR_APS, NULL, NULL) ? -1 : rc;
}

static char *trim(char *s)
{
	char *end;
	s += strspn(s, " \t");
	end = s + strlen(s);
	while (end > s && strchr("\r\n \t", end[-1]))
		*--end = 0;
	return s;
}

/* Same key/value and whitespace conventions as the AirLift service. */
static int credentials(char ssid[33], char password[65])
{
	char line[192];
	FILE *f = fopen("/mnt/sd/fruitjam/wifi.conf", "r");
	if (!f) {
		perror("/mnt/sd/fruitjam/wifi.conf");
		return -1;
	}
	while (fgets(line, sizeof(line), f)) {
		char *key = trim(line);
		char *v = strchr(key, '=');
		if (!v || key[0] == '#')
			continue;
		*v++ = 0;
		key = trim(key);
		v = trim(v);
		if (!strcmp(key, "SSID") || !strcmp(key, "PASSWORD")) {
			size_t cap = !strcmp(key, "SSID") ? 32 : 64;
			if (strlen(v) > cap) {
				fclose(f);
				return -1;
			}
			strcpy(cap == 32 ? ssid : password, v);
		}
	}
	fclose(f);
	if (!ssid[0])
		fprintf(stderr, "missing SSID in wifi.conf\n");
	return ssid[0] ? 0 : -1;
}

static int join(const char *ssid, const char *password)
{
	struct buffer sta = {0}, threshold = {0}, config = {0}, arg = {0};
	struct fj_wifi_state state;
	struct bytes result, name;
	unsigned int i;
	if (!*ssid || strlen(ssid) > 32 || strlen(password) > 64)
		return -1;
	if (control(FJ_WIFI_STATE, &state))
		return -1;
	if (state.associated) {
		if (request(ASSOCIATED_AP, NULL, &result))
			return -1;
		name = find(find(result, 2).bytes, 2).bytes;
		if (name.p && strnlen((const char *)name.p, name.n) == strlen(ssid) &&
		    !memcmp(name.p, ssid, strlen(ssid))) {
			puts("wlan0 associated");
			return 0;
		}
		if (request(DISCONNECT, NULL, NULL))
			return -1;
	}
	binary(&sta, 1, ssid, strlen(ssid));
	binary(&sta, 2, password, strlen(password));
	integer(&threshold, 2, *password ? 3 : 0); /* WPA2 or stronger, or open. */
	binary(&sta, 9, threshold.data, threshold.n);
	integer(&sta, 13, 3); /* SAE supports H2E and hunting-and-pecking. */
	binary(&config, 2, sta.data, sta.n);
	binary(&arg, 2, config.data, config.n);
	if (request(SET_CONFIG, &arg, NULL) || request(CONNECT, NULL, NULL))
		return -1;
	for (i = 0; i < 100; i++) {
		if (control(FJ_WIFI_STATE, &state))
			return -1;
		if (state.associated) {
			puts("wlan0 associated");
			return 0;
		}
		usleep(200000);
	}
	fprintf(stderr, "wlan0 association timed out\n");
	return -1;
}

int main(int argc, char **argv)
{
	struct fj_wifi_state s;
	char ssid[33] = "", password[65] = "";
	const char *cmd = argc > 1 ? argv[1] : "";
	int tries;
	if (!(argc == 2 && (!strcmp(cmd, "status") || !strcmp(cmd, "scan") ||
	    !strcmp(cmd, "join") || !strcmp(cmd, "disconnect"))) &&
	    !(argc == 4 && !strcmp(cmd, "join"))) {
		fputs("usage: fruitjam-wifi status|scan|join [SSID PASSWORD]|disconnect\n", stderr);
		return 2;
	}
	sock = socket(AF_INET, SOCK_DGRAM, 0);
	if (sock < 0) {
		perror("socket");
		return 1;
	}
	uid = (uint32_t)getpid() << 16;
	for (tries = 0; ; tries++) {
		if (control(FJ_WIFI_STATE, &s))
			return 1;
		if (s.ready || !strcmp(cmd, "status") || tries >= 40)
			break;
		usleep(200000);
	}
	if (!strcmp(cmd, "status")) {
		struct fj_wifi_stats counters;
		struct ifreq req = { .ifr_name = "wlan0", .ifr_data = (char *)&counters };
		printf("wlan0 C6 %u.%u.%u ready=%u station=%u associated=%u generation=%u "
		       "handshake=%u data_ready=%u transfers=%u invalid=%u spi_errors=%u\n",
		       s.firmware >> 16, s.firmware >> 8 & 255, s.firmware & 255,
		       s.ready, s.started, s.associated, s.generation, s.handshake,
		       s.data_ready, s.transfers, s.corrupt, s.spi_errors);
		/* Keep status usable against an older kernel with the same state ABI. */
		if (ioctl(sock, FJ_WIFI_STATS, &req) == 0)
			printf("throttled=%u pauses=%u refreshes=%u rx_nomem=%u rx_backlog_drops=%u\n",
			       counters.throttled, counters.pauses, counters.refreshes,
			       counters.rx_nomem, counters.rx_backlog_drops);
		if (s.ready) {
			struct bytes fw;
			if (request(GET_FW, NULL, &fw))
				return 1;
			printf("RPC firmware %u.%u.%u\n", (unsigned)find(fw, 2).number,
			       (unsigned)find(fw, 3).number, (unsigned)find(fw, 4).number);
		}
		return !s.ready;
	}
	if (!s.ready) {
		fputs("C6 has not completed the ESP-Hosted handshake\n", stderr);
		return 1;
	}
	if (!strcmp(cmd, "disconnect"))
		return request(DISCONNECT, NULL, NULL) != 0;
	if (start_station(&s))
		return 1;
	if (!strcmp(cmd, "scan"))
		return scan() != 0;
	if (argc == 4)
		return join(argv[2], argv[3]) != 0;
	if (credentials(ssid, password))
		return 1;
	return join(ssid, password) != 0;
}
