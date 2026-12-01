/*
 * mspsim: a Betaflight flight controller's MSP side, simulated, for the
 * mspbridge tests (test/test_mspbridge.py on the PC, test/msp_hil.sh on a
 * board over a real UART). Not in the image.
 *
 *   mspsim -p link | -d dev [-b baud] [-f statefile] [-u uart -r uart]
 *     -p link    create a pty, symlink its slave at link (removed at exit)
 *     -d dev     a real UART (board: /dev/ttyS4, TX/RX crossed with ttyS3)
 *     -u / -r    with -p, for UARTs each looped to itself (TX to its own RX):
 *                what mspbridge sends on the pty goes out of -u and is read
 *                back from it before the simulator sees it; replies go out
 *                of -r and back before mspbridge gets them. Every byte
 *                crosses a real UART at -b baud.
 *     -f file    values to answer with, re-read every 100 ms, e.g.
 *                "armed=1 mode=angle fs=0 cv=1680 ca=1234 mah=345 rssi=900
 *                 cap=1500 cells=4 silent=0 oldfw=0"
 *                mode: acro | angle | horizon | rescue; cv / ca in 0.01 V / A;
 *                silent=1: answer nothing (FC unplugged); oldfw=1: no
 *                MSP_STATUS_EX (answers $M!, like firmware before it)
 *
 * Answers MSP v1 requests like Betaflight 4.5 (src/main/msp/msp.c):
 * API_VERSION, BOXIDS, STATUS, STATUS_EX, ANALOG, BATTERY_STATE; anything
 * else gets an error reply. '#' outside a frame enters a tiny CLI ("status",
 * "exit"). Logs one line per BOXIDS / API_VERSION / unknown request and CLI
 * event on stdout.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "../src/serial.h"

static int g_fd = -1;            /* the bridge's side: pty master or UART */
static int g_out = -1;           /* replies are written here (g_fd, or the -r UART) */
static const char *g_link;
static volatile sig_atomic_t g_quit;
static void on_signal(int s) { (void)s; g_quit = 1; }

/* active boxes in Betaflight's order (boxId enum), as permanent ids:
 * ARM ANGLE HORIZON FAILSAFE GPSRESCUE ANTIGRAVITY BEEPER BLACKBOX AIRMODE PREARM */
static const uint8_t BOXES[] = { 0, 1, 2, 27, 46, 4, 13, 26, 28, 36 };
enum { BIT_ARM, BIT_ANGLE, BIT_HORIZON, BIT_FAILSAFE, BIT_RESCUE };

static struct {
	int armed, fs, cv, ca, mah, rssi, cap, cells, silent, oldfw;
	char mode[32];
} S = { 0, 0, 1680, 0, 0, 1023, 0, 4, 0, 0, "acro" };

static void read_state(const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f)
		return;
	char k[32], v[32];
	while (fscanf(f, " %31[^= ]=%31s", k, v) == 2) {
		int n = atoi(v);
		if (!strcmp(k, "armed")) S.armed = n;
		else if (!strcmp(k, "fs")) S.fs = n;
		else if (!strcmp(k, "cv")) S.cv = n;
		else if (!strcmp(k, "ca")) S.ca = n;
		else if (!strcmp(k, "mah")) S.mah = n;
		else if (!strcmp(k, "rssi")) S.rssi = n;
		else if (!strcmp(k, "cap")) S.cap = n;
		else if (!strcmp(k, "cells")) S.cells = n;
		else if (!strcmp(k, "silent")) S.silent = n;
		else if (!strcmp(k, "oldfw")) S.oldfw = n;
		else if (!strcmp(k, "mode")) snprintf(S.mode, sizeof S.mode, "%s", v);
	}
	fclose(f);
}

static void out(const void *d, size_t n)
{
	const uint8_t *p = d;
	while (n) {
		ssize_t k = write(g_out, p, n);
		if (k > 0) { p += k; n -= (size_t)k; continue; }
		if (k < 0 && errno != EAGAIN && errno != EINTR) return;
		struct pollfd w = { .fd = g_out, .events = POLLOUT };
		poll(&w, 1, 20);
	}
}
static void outs(const char *s) { out(s, strlen(s)); }

static void reply(uint8_t cmd, const uint8_t *p, uint8_t n, int err)
{
	uint8_t f[6 + 256];
	f[0] = '$'; f[1] = 'M'; f[2] = err ? '!' : '>'; f[3] = n; f[4] = cmd;
	uint8_t ck = n ^ cmd;
	for (int i = 0; i < n; i++) {
		f[5 + i] = p[i];
		ck ^= p[i];
	}
	f[5 + n] = ck;
	out(f, 6u + n);
}

static uint8_t *w16(uint8_t *p, unsigned v) { p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; return p + 2; }
static uint8_t *w32(uint8_t *p, uint32_t v) { return w16(w16(p, v & 0xffff), v >> 16); }

static void answer(uint8_t cmd)
{
	uint8_t b[64], *p = b;
	switch (cmd) {
	case 1:         /* API_VERSION */
		printf("req api_version\n");
		*p++ = 0; *p++ = 1; *p++ = 46;
		break;
	case 119:       /* BOXIDS */
		printf("req boxids\n");
		memcpy(b, BOXES, sizeof BOXES);
		p = b + sizeof BOXES;
		break;
	case 150:       /* STATUS_EX */
		if (S.oldfw) { reply(cmd, b, 0, 1); return; }
		/* fall through */
	case 101: {     /* STATUS */
		uint32_t fl = 0;
		if (S.armed) fl |= 1u << BIT_ARM;
		if (S.fs) fl |= 1u << BIT_FAILSAFE;
		if (!strcmp(S.mode, "angle")) fl |= 1u << BIT_ANGLE;
		if (!strcmp(S.mode, "horizon")) fl |= 1u << BIT_HORIZON;
		if (!strcmp(S.mode, "rescue")) fl |= 1u << BIT_RESCUE;
		p = w16(p, 125); p = w16(p, 0); p = w16(p, 0x21);
		p = w32(p, fl);
		*p++ = 0; p = w16(p, 12);
		if (cmd == 150) { *p++ = 4; *p++ = 0; } else p = w16(p, 0);
		*p++ = 0;                               /* no extra mode bytes */
		*p++ = 26; p = w32(p, S.armed ? 0 : 0x40); *p++ = 0;
		p = w16(p, 41);                         /* CPU temp */
		break;
	}
	case 110:       /* ANALOG */
		*p++ = (uint8_t)(S.cv / 10 > 255 ? 255 : S.cv / 10);
		p = w16(p, (unsigned)S.mah); p = w16(p, (unsigned)S.rssi);
		p = w16(p, (unsigned)(uint16_t)(int16_t)S.ca); p = w16(p, (unsigned)S.cv);
		break;
	case 130:       /* BATTERY_STATE */
		*p++ = (uint8_t)S.cells; p = w16(p, (unsigned)S.cap);
		*p++ = (uint8_t)(S.cv / 10 > 255 ? 255 : S.cv / 10);
		p = w16(p, (unsigned)S.mah); p = w16(p, (unsigned)(uint16_t)(int16_t)S.ca);
		*p++ = 0; p = w16(p, (unsigned)S.cv);
		break;
	default:
		printf("req unknown %u\n", cmd);
		reply(cmd, b, 0, 1);
		return;
	}
	reply(cmd, b, (uint8_t)(p - b), 0);
}

/* ---- CLI ---------------------------------------------------------------- */
static int g_cli;
static char g_line[128];
static size_t g_ll;

static void cli_byte(uint8_t c)
{
	if (c == '\r' || c == '\n') {
		g_line[g_ll] = 0;
		g_ll = 0;
		if (!g_line[0])
			return;
		if (!strcmp(g_line, "exit")) {
			outs("\r\nLeaving CLI mode, unsaved changes lost.\r\n");
			printf("cli exit\n");
			g_cli = 0;
		} else if (!strcmp(g_line, "status")) {
			outs("\r\nMCU STM32F7X2 Clock=216MHz (mspsim)\r\n\r\n# ");
		} else {
			outs("\r\nUnknown command, try 'help'\r\n\r\n# ");
		}
		return;
	}
	if (g_ll < sizeof g_line - 1)
		g_line[g_ll++] = (char)c;
	out(&c, 1);                     /* echo */
}

static void cleanup(void)
{
	if (g_link)
		unlink(g_link);
}

int main(int argc, char **argv)
{
	const char *dev = NULL, *state = NULL, *up_dev = NULL, *dn_dev = NULL;
	int baud = 115200, opt, up = -1, dn = -1;
	while ((opt = getopt(argc, argv, "p:d:b:f:u:r:")) != -1) {
		switch (opt) {
		case 'p': g_link = optarg; break;
		case 'd': dev = optarg; break;
		case 'b': baud = atoi(optarg); break;
		case 'f': state = optarg; break;
		case 'u': up_dev = optarg; break;
		case 'r': dn_dev = optarg; break;
		default:
			fprintf(stderr, "usage: %s -p link | -d dev [-b baud] [-f statefile] [-u uart -r uart]\n", argv[0]);
			return 2;
		}
	}
	if (!g_link == !dev || !up_dev != !dn_dev || (up_dev && !g_link)) {
		fprintf(stderr, "mspsim: one of -p / -d; -u and -r together, with -p\n");
		return 2;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_signal;
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);

	if (g_link) {
		g_fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
		if (g_fd < 0 || grantpt(g_fd) || unlockpt(g_fd)) { perror("mspsim: pty"); return 1; }
		struct termios t;
		tcgetattr(g_fd, &t);
		cfmakeraw(&t);
		tcsetattr(g_fd, TCSANOW, &t);
		unlink(g_link);
		if (symlink(ptsname(g_fd), g_link)) { perror(g_link); return 1; }
		atexit(cleanup);
	} else {
		if ((g_fd = serial_open(dev, baud, O_RDWR | O_NONBLOCK)) < 0)
			return 1;
		tcflush(g_fd, TCIOFLUSH);
	}
	g_out = g_fd;
	if (up_dev) {
		if ((up = serial_open(up_dev, baud, O_RDWR | O_NONBLOCK)) < 0 ||
		    (dn = serial_open(dn_dev, baud, O_RDWR | O_NONBLOCK)) < 0)
			return 1;
		tcflush(up, TCIOFLUSH);
		tcflush(dn, TCIOFLUSH);
		g_out = dn;
		printf("mspsim: %s, requests via %s, replies via %s @ %d\n", g_link, up_dev, dn_dev, baud);
	} else
		printf("mspsim: %s @ %d\n", g_link ? g_link : dev, baud);
	if (state)
		read_state(state);

	/* v1 request parser: $ M < size cmd payload checksum */
	int st = 0;
	uint8_t size = 0, cmd = 0, ck = 0, got = 0;
	struct timespec last = { 0, 0 };
	while (!g_quit) {
		struct pollfd p[3] = {
			{ .fd = g_fd, .events = POLLIN },
			{ .fd = up, .events = POLLIN },         /* -1: ignored */
			{ .fd = dn, .events = POLLIN },
		};
		int r = poll(p, 3, 100);
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (state && (now.tv_sec - last.tv_sec) * 1000 + (now.tv_nsec - last.tv_nsec) / 1000000 >= 100) {
			read_state(state);
			last = now;
		}
		if (r <= 0)
			continue;
		uint8_t d[512];
		ssize_t n = 0;
		if (up >= 0) {
			/* relay: bridge -> up UART -> (loop) -> simulator; replies were
			 * written to the down UART -> (loop) -> bridge */
			if (p[0].revents & (POLLIN | POLLHUP)) {
				ssize_t k = read(g_fd, d, sizeof d);
				if (k > 0) {
					g_out = up;
					out(d, (size_t)k);
					g_out = dn;
				} else
					usleep(50000);
			}
			if (p[2].revents & POLLIN) {
				ssize_t k = read(dn, d, sizeof d);
				if (k > 0) {
					g_out = g_fd;
					out(d, (size_t)k);
					g_out = dn;
				}
			}
			if (p[1].revents & POLLIN)
				n = read(up, d, sizeof d);
			if (n <= 0)
				continue;
		} else {
			n = read(g_fd, d, sizeof d);
			if (n <= 0) {
				usleep(50000);          /* pty: nobody has the other end open yet */
				continue;
			}
		}
		for (ssize_t i = 0; i < n; i++) {
			uint8_t c = d[i];
			if (g_cli) { cli_byte(c); continue; }
			switch (st) {
			case 0:
				if (c == '$') st = 1;
				else if (c == '#') {
					printf("cli enter\n");
					g_cli = 1;
					g_ll = 0;
					outs("\r\nEntering CLI Mode, type 'exit' to return, or 'help'\r\n\r\n# ");
				}
				break;
			case 1: st = c == 'M' ? 2 : 0; break;
			case 2: st = c == '<' ? 3 : 0; break;
			case 3: size = c; ck = c; got = 0; st = 4; break;
			case 4: cmd = c; ck ^= c; st = size ? 5 : 6; break;
			case 5: ck ^= c; if (++got == size) st = 6; break;
			case 6:
				if (c == ck && !S.silent)
					answer(cmd);
				st = 0;
				break;
			}
		}
	}
	close(g_fd);
	if (up >= 0) {
		close(up);
		close(dn);
	}
	return 0;
}
