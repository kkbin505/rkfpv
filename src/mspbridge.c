/*
 * mspbridge: a Betaflight flight controller (MSP on a UART) for rkfpv's OSD
 * and the ground station, plus a TCP forward for Betaflight Configurator.
 *
 *   polling:  every 1/hz s ask the FC (MSP v1) for
 *               MSP_BOXIDS        once (again after the FC was gone)
 *               MSP_STATUS_EX     flight-mode bits: armed, angle, rescue...
 *               MSP_ANALOG        voltage, current, mAh, rssi
 *               MSP_BATTERY_STATE every round until it answers, then every
 *                                 5th: capacity -> remaining %
 *   output:   the same few MAVLink messages rkfpv decodes from an ArduPilot
 *             or INAV FC (src/telem.c): HEARTBEAT, SYS_STATUS,
 *             BATTERY_STATUS, RC_CHANNELS_RAW, one datagram per round, to
 *             -o (wfb_tx -p 16: the ground station gets them too) and every
 *             -c (rkfpv OSD). Mode numbers as Betaflight's own MAVLink
 *             telemetry (ArduCopter: ACRO, STABILIZE for angle/horizon),
 *             plus RTL for GPS rescue.
 *   forward:  -l PORT: TCP on all addresses, one client at a time
 *             (tcp://10.0.0.1:5761 in Betaflight Configurator). While it is
 *             connected polling stops and bytes pass raw both ways (MSP
 *             v1/v2 and the CLI); a second client is refused. Only started
 *             in hotspot / USB debug mode, never in flight.
 *
 *   mspbridge [-d /dev/ttyS3] [-b 115200] [-o 127.0.0.1:14551]
 *             [-c 127.0.0.1:14560]... [-r 5] [-l 0] [-s 0]
 *
 * Reply layouts: Betaflight 4.5 src/main/msp/msp.c; older firmware sends
 * shorter replies (missing fields stay unknown) and may lack STATUS_EX
 * (then MSP_STATUS, same start).
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "serial.h"

#define MSP_STATUS        101
#define MSP_ANALOG        110
#define MSP_BOXIDS        119
#define MSP_BATTERY_STATE 130
#define MSP_STATUS_EX     150

/* Betaflight permanent box ids (msp_box.c) */
#define BOX_ARM       0
#define BOX_ANGLE     1
#define BOX_HORIZON   2
#define BOX_FAILSAFE  27
#define BOX_GPSRESCUE 46

/* MAVLink (common.xml) */
#define MSG_HEARTBEAT       0
#define MSG_SYS_STATUS      1
#define MSG_RC_CHANNELS_RAW 35
#define MSG_BATTERY_STATUS  147
#define MAV_TYPE_QUADROTOR  2
#define MAV_AUTOPILOT_GENERIC 0
#define MAV_MODE_FLAG_CUSTOM_MODE_ENABLED 1
#define MAV_MODE_FLAG_STABILIZE_ENABLED 16
#define MAV_MODE_FLAG_MANUAL_INPUT_ENABLED 64
#define MAV_MODE_FLAG_SAFETY_ARMED 128
#define MAV_STATE_STANDBY  3
#define MAV_STATE_ACTIVE   4
#define MAV_STATE_CRITICAL 5
#define COPTER_STABILIZE 0
#define COPTER_ACRO      1
#define COPTER_RTL       6

#define FC_LOST_MS 3000          /* no reply this long: FC gone */
#define QUIET_MS 100             /* after a client connects: drop replies to our last poll */
#define MAX_COPY 4
#define MAX_BOXES 64

static volatile sig_atomic_t g_quit;
static void on_signal(int s) { (void)s; g_quit = 1; }

static uint64_t now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

typedef struct {
	int st;                         /* parser state */
	uint8_t dir, size, cmd, ck;
	uint8_t buf[256];
	int len;
} msp_rx_t;

typedef struct {
	int ser, udp, lst, cli;
	struct sockaddr_in dst[1 + MAX_COPY];
	int ndst;
	int period_ms, round, status_cmd;
	uint64_t t0, next_poll, last_reply, cli_since;
	int alive;

	uint8_t boxes[MAX_BOXES];       /* permanent id of each mode bit */
	int nboxes, have_boxids;
	int have_status, have_analog;
	uint32_t flags;                 /* first 32 mode bits */
	int volts_cv, amps_ca, mah, rssi;       /* 0.01 V, 0.01 A, mAh, 0..1023 */
	int have_batt, cap, cells;      /* BATTERY_STATE: mAh, 0 = unknown */
	uint8_t seq;

	unsigned long long polls, replies, errors, datagrams, up, down, refused, clients;
	msp_rx_t rx;
} bridge_t;

static int parse_hostport(const char *s, struct sockaddr_in *a)
{
	char host[64];
	const char *colon = strrchr(s, ':');
	memset(a, 0, sizeof(*a));
	a->sin_family = AF_INET;
	if (!colon || (size_t)(colon - s) >= sizeof(host))
		return -1;
	memcpy(host, s, colon - s);
	host[colon - s] = '\0';
	int port = atoi(colon + 1);
	if (port <= 0 || port > 65535 || inet_pton(AF_INET, host, &a->sin_addr) != 1)
		return -1;
	a->sin_port = htons(port);
	return 0;
}

static ssize_t write_all(int fd, const uint8_t *d, size_t n)
{
	size_t w = 0;
	while (w < n) {
		ssize_t k = write(fd, d + w, n - w);
		if (k > 0) { w += (size_t)k; continue; }
		if (k < 0 && errno != EAGAIN && errno != EINTR) break;
		struct pollfd wp = { .fd = fd, .events = POLLOUT };
		if (poll(&wp, 1, 50) == 0) break;      /* UART stuck: drop the rest */
	}
	return (ssize_t)w;
}

/* ---- MSP ------------------------------------------------------------- */

static void msp_request(bridge_t *b, uint8_t cmd)
{
	uint8_t f[6] = { '$', 'M', '<', 0, cmd, cmd };  /* checksum = size ^ cmd */
	write_all(b->ser, f, sizeof f);
	b->polls++;
}

static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t u32(const uint8_t *p) { return u16(p) | (uint32_t)u16(p + 2) << 16; }

static void fc_lost(bridge_t *b)
{
	b->alive = 0;
	b->have_boxids = b->have_status = b->have_analog = 0;
	b->have_batt = b->cap = b->cells = 0;
}

static void on_reply(bridge_t *b, uint8_t cmd, const uint8_t *p, int n, int err)
{
	uint64_t now = now_ms();
	b->last_reply = now;
	if (!b->alive) {
		b->alive = 1;
		fprintf(stderr, "mspbridge: flight controller answers\n");
	}
	if (err) {
		b->errors++;
		if (cmd == MSP_STATUS_EX && b->status_cmd == MSP_STATUS_EX) {
			b->status_cmd = MSP_STATUS;     /* old firmware */
			fprintf(stderr, "mspbridge: no MSP_STATUS_EX, using MSP_STATUS\n");
		}
		return;
	}
	b->replies++;
	switch (cmd) {
	case MSP_BOXIDS:
		b->nboxes = n < MAX_BOXES ? n : MAX_BOXES;
		memcpy(b->boxes, p, (size_t)b->nboxes);
		b->have_boxids = 1;
		break;
	case MSP_STATUS:
	case MSP_STATUS_EX:
		if (n >= 10) {
			b->flags = u32(p + 6);
			b->have_status = 1;
		}
		break;
	case MSP_ANALOG:
		if (n >= 7) {
			b->mah = u16(p + 1);
			b->rssi = u16(p + 3);
			b->amps_ca = (int16_t)u16(p + 5);
			b->volts_cv = n >= 9 ? u16(p + 7) : p[0] * 10;
			b->have_analog = 1;
		}
		break;
	case MSP_BATTERY_STATE:
		if (n >= 3) {
			b->cells = p[0];
			b->cap = u16(p + 1);
			b->have_batt = 1;
		}
		break;
	}
}

/* $M> / $M! replies; anything else (our own requests echoed, noise) skipped */
static void msp_parse(bridge_t *b, const uint8_t *d, size_t n)
{
	msp_rx_t *r = &b->rx;
	for (size_t i = 0; i < n; i++) {
		uint8_t c = d[i];
		switch (r->st) {
		case 0: r->st = c == '$'; break;
		case 1: r->st = c == 'M' ? 2 : c == '$'; break;
		case 2:
			if (c == '>' || c == '!') { r->dir = c; r->st = 3; }
			else r->st = c == '$';
			break;
		case 3: r->size = c; r->ck = c; r->len = 0; r->st = 4; break;
		case 4:
			r->cmd = c; r->ck ^= c;
			r->st = r->size ? 5 : 6;
			break;
		case 5:
			r->buf[r->len++] = c; r->ck ^= c;
			if (r->len == r->size) r->st = 6;
			break;
		case 6:
			if (c == r->ck)
				on_reply(b, r->cmd, r->buf, r->len, r->dir == '!');
			else
				b->errors++;
			r->st = 0;
			break;
		}
	}
}

static int mode_on(const bridge_t *b, uint8_t id)
{
	for (int i = 0; i < b->nboxes && i < 32; i++)
		if (b->boxes[i] == id)
			return (b->flags >> i) & 1;
	return 0;
}

/* ---- MAVLink out ------------------------------------------------------ */

static uint16_t crc_acc(uint8_t c, uint16_t crc)
{
	uint8_t t = c ^ (uint8_t)(crc & 0xff);
	t ^= (uint8_t)(t << 4);
	return (uint16_t)((crc >> 8) ^ ((uint16_t)t << 8) ^ ((uint16_t)t << 3) ^ (t >> 4));
}

/* v1 frame, sysid 1 / compid 1, at o; returns its length */
static int mav1(bridge_t *b, uint8_t *o, uint8_t id, uint8_t crc_extra, const uint8_t *p, uint8_t len)
{
	o[0] = 0xFE; o[1] = len; o[2] = b->seq++; o[3] = 1; o[4] = 1; o[5] = id;
	memcpy(o + 6, p, len);
	uint16_t crc = 0xFFFF;
	for (int i = 1; i < 6 + len; i++)
		crc = crc_acc(o[i], crc);
	crc = crc_acc(crc_extra, crc);
	o[6 + len] = crc & 0xff;
	o[7 + len] = crc >> 8;
	return 8 + len;
}

static void put16(uint8_t *p, uint16_t v) { p[0] = v & 0xff; p[1] = v >> 8; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }

static void emit(bridge_t *b, uint64_t now)
{
	uint8_t d[256], p[64];
	int n = 0;
	int armed = mode_on(b, BOX_ARM), fs = mode_on(b, BOX_FAILSAFE);
	int stab = mode_on(b, BOX_ANGLE) || mode_on(b, BOX_HORIZON);

	memset(p, 0, 9);
	put32(p, mode_on(b, BOX_GPSRESCUE) ? COPTER_RTL : stab ? COPTER_STABILIZE : COPTER_ACRO);
	p[4] = MAV_TYPE_QUADROTOR;
	p[5] = MAV_AUTOPILOT_GENERIC;
	p[6] = MAV_MODE_FLAG_CUSTOM_MODE_ENABLED | MAV_MODE_FLAG_MANUAL_INPUT_ENABLED |
	       (stab ? MAV_MODE_FLAG_STABILIZE_ENABLED : 0) | (armed ? MAV_MODE_FLAG_SAFETY_ARMED : 0);
	p[7] = fs ? MAV_STATE_CRITICAL : armed ? MAV_STATE_ACTIVE : MAV_STATE_STANDBY;
	p[8] = 3;
	n += mav1(b, d + n, MSG_HEARTBEAT, 50, p, 9);

	if (b->have_analog) {
		int rem = -1;
		if (b->cap > 0) {
			rem = 100 - b->mah * 100 / b->cap;
			rem = rem < 0 ? 0 : rem > 100 ? 100 : rem;
		}
		memset(p, 0, 31);
		put16(p + 14, (uint16_t)(b->volts_cv * 10));    /* mV */
		put16(p + 16, (uint16_t)(int16_t)b->amps_ca);   /* cA */
		p[30] = (uint8_t)(int8_t)rem;
		n += mav1(b, d + n, MSG_SYS_STATUS, 124, p, 31);

		memset(p, 0, 36);
		put32(p, (uint32_t)b->mah);                     /* current_consumed */
		put32(p + 4, 0xFFFFFFFFu);                      /* energy: unknown */
		put16(p + 8, 0x7FFF);                           /* temperature: unknown */
		put16(p + 10, (uint16_t)(b->volts_cv * 10));
		for (int i = 1; i < 10; i++)
			put16(p + 10 + 2 * i, 0xFFFF);
		put16(p + 30, (uint16_t)(int16_t)b->amps_ca);
		p[35] = (uint8_t)(int8_t)rem;
		n += mav1(b, d + n, MSG_BATTERY_STATUS, 154, p, 36);

		memset(p, 0, 22);
		put32(p, (uint32_t)(now - b->t0));
		for (int i = 0; i < 8; i++)
			put16(p + 4 + 2 * i, 0xFFFF);
		int r = b->rssi > 1023 ? 1023 : b->rssi;
		p[21] = (uint8_t)((r * 254 + 511) / 1023);
		n += mav1(b, d + n, MSG_RC_CHANNELS_RAW, 244, p, 22);
	}
	for (int i = 0; i < b->ndst; i++)
		sendto(b->udp, d, (size_t)n, 0, (struct sockaddr *)&b->dst[i], sizeof b->dst[i]);
	b->datagrams++;
}

static void poll_tick(bridge_t *b)
{
	uint64_t now = now_ms();
	if (b->cli >= 0 || now < b->next_poll)
		return;
	b->next_poll = now + (uint64_t)b->period_ms;
	if (b->alive && now - b->last_reply > FC_LOST_MS) {
		fprintf(stderr, "mspbridge: no answer from the flight controller\n");
		fc_lost(b);
	}
	if (b->alive && b->have_boxids && b->have_status)
		emit(b, now);
	if (!b->have_boxids)
		msp_request(b, MSP_BOXIDS);
	msp_request(b, (uint8_t)b->status_cmd);
	msp_request(b, MSP_ANALOG);
	if (!b->have_batt || b->round % 5 == 0)
		msp_request(b, MSP_BATTERY_STATE);
	b->round++;
}

/* ---- TCP forward ------------------------------------------------------ */

static int listen_tcp(int port)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
	if (fd < 0)
		return -1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	struct sockaddr_in a;
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons((uint16_t)port);
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	if (bind(fd, (struct sockaddr *)&a, sizeof a) || listen(fd, 2)) {
		close(fd);
		return -1;
	}
	return fd;
}

static void client_accept(bridge_t *b)
{
	struct sockaddr_in a;
	socklen_t al = sizeof a;
	int fd = accept(b->lst, (struct sockaddr *)&a, &al);
	if (fd < 0)
		return;
	char ip[INET_ADDRSTRLEN] = "?";
	inet_ntop(AF_INET, &a.sin_addr, ip, sizeof ip);
	if (b->cli >= 0) {
		fprintf(stderr, "mspbridge: %s refused, a client is connected\n", ip);
		close(fd);
		b->refused++;
		return;
	}
	int one = 1;
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
	struct timeval tv = { 0, 200000 };     /* a stuck client never stalls the UART */
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
	b->cli = fd;
	b->cli_since = now_ms();
	b->clients++;
	fprintf(stderr, "mspbridge: %s connected, polling paused\n", ip);
}

static void client_close(bridge_t *b)
{
	close(b->cli);
	b->cli = -1;
	memset(&b->rx, 0, sizeof b->rx);
	/* modes may have been changed: ask for the box ids again */
	b->have_boxids = 0;
	b->next_poll = now_ms();
	fprintf(stderr, "mspbridge: client gone, polling again\n");
}

/* ---- main ------------------------------------------------------------- */

static void usage(const char *p)
{
	fprintf(stderr,
		"usage: %s [options]\n"
		"  -d dev       serial device                   (/dev/ttyS3)\n"
		"  -b baud      baud rate                       (115200)\n"
		"  -o ip:port   MAVLink out (wfb_tx -u)         (127.0.0.1:14551)\n"
		"  -c ip:port   also send it there (rkfpv OSD), up to %d times\n"
		"  -r hz        poll rate                       (5)\n"
		"  -l port      TCP forward for Betaflight Configurator (0 = off)\n"
		"  -s sec       print stats every sec           (0 = off)\n", p, MAX_COPY);
}

int main(int argc, char **argv)
{
	const char *dev = "/dev/ttyS3", *out = "127.0.0.1:14551";
	int baud = 115200, hz = 5, port = 0, stats = 0, opt;
	static bridge_t b;
	b.lst = b.cli = -1;
	b.status_cmd = MSP_STATUS_EX;

	const char *copies[MAX_COPY];
	int ncopy = 0;
	while ((opt = getopt(argc, argv, "d:b:o:c:r:l:s:h")) != -1) {
		switch (opt) {
		case 'd': dev = optarg; break;
		case 'b': baud = atoi(optarg); break;
		case 'o': out = optarg; break;
		case 'c':
			if (ncopy == MAX_COPY) {
				fprintf(stderr, "at most %d -c\n", MAX_COPY);
				return 1;
			}
			copies[ncopy++] = optarg;
			break;
		case 'r': hz = atoi(optarg); break;
		case 'l': port = atoi(optarg); break;
		case 's': stats = atoi(optarg); break;
		default: usage(argv[0]); return opt == 'h' ? 0 : 1;
		}
	}
	if (hz < 1) hz = 1;
	if (hz > 20) hz = 20;
	b.period_ms = 1000 / hz;
	if (parse_hostport(out, &b.dst[b.ndst++])) {
		fprintf(stderr, "bad -o %s\n", out);
		return 1;
	}
	for (int i = 0; i < ncopy; i++)
		if (parse_hostport(copies[i], &b.dst[b.ndst++])) {
			fprintf(stderr, "bad -c %s\n", copies[i]);
			return 1;
		}
	if (port < 0 || port > 65535) {
		fprintf(stderr, "bad -l %d\n", port);
		return 1;
	}

	b.ser = serial_open(dev, baud, O_RDWR | O_NONBLOCK);
	if (b.ser < 0)
		return 1;
	tcflush(b.ser, TCIOFLUSH);
	b.udp = socket(AF_INET, SOCK_DGRAM, 0);
	if (b.udp < 0) {
		perror("udp");
		return 1;
	}
	if (port && (b.lst = listen_tcp(port)) < 0) {
		fprintf(stderr, "mspbridge: cannot listen on tcp %d: %s\n", port, strerror(errno));
		return 1;
	}

	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);

	fprintf(stderr, "mspbridge: %s@%d, MAVLink -> %s + %d copies, %d Hz, tcp forward %d\n",
		dev, baud, out, ncopy, hz, port);

	b.t0 = b.next_poll = now_ms();
	uint64_t t_stats = b.t0;
	while (!g_quit) {
		struct pollfd p[3] = {
			{ .fd = b.ser, .events = POLLIN },
			{ .fd = b.lst, .events = POLLIN },
			{ .fd = b.cli, .events = POLLIN },
		};
		int64_t left = (int64_t)b.next_poll - (int64_t)now_ms();
		int timeout = b.cli >= 0 ? 200 : left > 0 ? (int)left : 0;
		if (poll(p, 3, timeout) < 0 && errno != EINTR)
			break;

		if (p[0].revents & POLLIN) {
			uint8_t d[1024];
			ssize_t n = read(b.ser, d, sizeof d);
			if (n > 0 && b.cli < 0) {
				msp_parse(&b, d, (size_t)n);
			} else if (n > 0 && now_ms() - b.cli_since >= QUIET_MS) {
				if (send(b.cli, d, (size_t)n, MSG_NOSIGNAL) < 0 && errno != EAGAIN)
					client_close(&b);
				else
					b.down += (unsigned long long)n;
			}
		}
		if (p[1].revents & POLLIN)
			client_accept(&b);
		if (b.cli >= 0 && (p[2].revents & (POLLIN | POLLHUP | POLLERR))) {
			uint8_t d[1024];
			ssize_t n = recv(b.cli, d, sizeof d, 0);
			if (n <= 0)
				client_close(&b);
			else
				b.up += (unsigned long long)write_all(b.ser, d, (size_t)n);
		}
		poll_tick(&b);

		if (stats && now_ms() - t_stats >= (uint64_t)stats * 1000u) {
			fprintf(stderr, "stats: polls %llu, replies %llu, errors %llu, datagrams %llu, "
				"tcp clients %llu refused %llu up %llu B down %llu B\n",
				b.polls, b.replies, b.errors, b.datagrams, b.clients, b.refused, b.up, b.down);
			t_stats = now_ms();
		}
	}
	if (b.cli >= 0)
		close(b.cli);
	if (b.lst >= 0)
		close(b.lst);
	close(b.udp);
	close(b.ser);
	return 0;
}
