/*
 * fpvd: `fpv` command service over UDP.
 *
 * Lets a ground station / the PC configurator run `fpv` subcommands on the
 * air unit over any IP path: USB RNDIS today, the wfb-ng tunnel later
 * (issue #1). It runs `fpv` only, never a shell, with arguments checked
 * against a strict character set.
 *
 * Protocol (one request per datagram, ASCII):
 *
 *   request:  FPV1 <id> <cmd> [arg ...]
 *   reply:    FPV1 <id> <seq>/<total>\n<chunk>      (one or more datagrams)
 *
 *   <id>     1-16 chars [A-Za-z0-9_-], chosen by the client, new per request
 *   <cmd>    get set schema status log restart mode reset dvr preview hotspot
 *            iq blackbox plugins version (the list is in fpvcmd.c, shared
 *            with dvrhttpd), or ping
 *   payload  the JSON that `fpv <cmd> [arg ...] --json` prints, split into
 *            chunks of at most CHUNK bytes; seq counts from 1
 *
 * Radio path (-r): wfb_rx hands uplink datagrams to a second socket from an
 * ephemeral port, so replies there go to a fixed address instead (the
 * downlink wfb_tx's input). That socket only takes get, set, schema, status,
 * log, restart, version, dvr status|start|stop|list, blackbox status and
 * iq status|list (RADIO_ALLOWED, RADIO_SUB): nothing that takes the link
 * down (mode, hotspot, reset, preview), installs code (plugins, iq install)
 * or destroys data (dvr format / delete / delete-all, iq rollback).
 *
 *   ground: udp -> wfb_tx -p 145 ==> air: wfb_rx -p 145 -> fpvd -r <port>
 *   ground: udp <- wfb_rx -p 17  <== air: wfb_tx -p 17  <- fpvd reply
 *
 * fpv runs radio requests with FPV_ORIGIN=radio in its environment (and
 * every other request without it). files/fpv then refuses, over the radio,
 * settings that cut the link or lock the radio out, open the hotspot or the
 * FC uplink, delete recordings or raise TX power above the default, and
 * reads the hotspot password back empty. Requests can't set it: they are
 * argv words only.
 *
 * The link may drop datagrams, so a client resends a request with the SAME
 * id until it has every chunk. fpvd keeps the last CACHE replies for
 * CACHE_TTL_MS and answers a repeated request (same id, same sender, same
 * text) from the cache instead of running the command again: a retried
 * `restart` or `set` is not executed twice. The same id with another
 * command is a new request.
 *
 * Hotspot clients (anyone with the WiFi password, on wlan0) get the same
 * rule as in dvrhttpd: no `dvr format` and no `mode fpv` (which turns ADB
 * off at every boot); those need the USB cable (fpvcmd_cable_only). The
 * interface a datagram arrived on (IP_PKTINFO) decides: usb* / rndis* / lo
 * is the cable, anything else or unknown counts as the hotspot. -W treats
 * every client as a hotspot client.
 *
 *   fpvd [-p 7000] [-b 0.0.0.0] [-f /usr/bin/fpv] [-v] [-W]
 *        [-r <port>:<reply ip>:<reply port>]          radio path, 127.0.0.1 only
 *        [-a <adc file>] [-H 2000] [-m /tmp/mode.status] [-x /etc/init.d/S99fpv]
 *
 * Hotspot button: the board's BOOT button, which pulls SARADC channel 0 to
 * GND (1023 released, ~10 pressed). fpvd reads it every BUTTON_POLL_MS;
 * held for 2 s it runs "<script> hotspot-off" if the mode file says
 * "hotspot", else "<script> hotspot-on", in the background. One action per
 * press: the button must be released before it counts again. Ignored while
 * the mode is not set yet or "switching" (boot still running, or a change in
 * progress). BOOT held at power-up enters maskrom, so there is no boot-time
 * decision. State: /tmp/switch.status.
 */
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "fpvcmd.h"

#define MAGIC       "FPV1"
#define MAX_REQ     1024
#define MAX_ARGS    FPVCMD_MAX_ARGS
#define MAX_ID      16
#define CHUNK       1200          /* fits a wfb-ng packet with room for headers */
#define CACHE       8
#define CACHE_TTL_MS 30000
#define EXEC_TIMEOUT_MS 20000

static volatile sig_atomic_t g_quit;
static void on_signal(int s) { (void)s; g_quit = 1; }

static int g_verbose;
static int g_all_hotspot;               /* -W: every client is a hotspot client */

/* what the radio socket accepts (ping is handled before): reading, settings,
 * recording on/off. Nothing that takes the link down (mode, hotspot, reset,
 * preview), installs code (plugins, iq install) or destroys data (dvr
 * format / delete, iq rollback) */
static const char *const RADIO_ALLOWED[] = {
	"get", "set", "schema", "status", "log", "restart", "version", NULL
};
/* <cmd> <sub>: allowed subcommands; no subcommand = the first one (fpv's default) */
static const char *const RADIO_SUB[][6] = {
	{ "dvr", "status", "start", "stop", "list", NULL },
	{ "blackbox", "status", NULL },
	{ "iq", "status", "list", NULL },
};

static int in_list(const char *s, const char *const *list)
{
	for (int i = 0; list[i]; i++)
		if (!strcmp(s, list[i]))
			return 1;
	return 0;
}

static int radio_allowed(char **args, int nargs)
{
	if (in_list(args[0], RADIO_ALLOWED))
		return 1;
	for (size_t i = 0; i < sizeof RADIO_SUB / sizeof RADIO_SUB[0]; i++)
		if (!strcmp(args[0], RADIO_SUB[i][0]))
			return nargs == 1 || in_list(args[1], RADIO_SUB[i] + 1);
	return 0;
}
static const char *g_fpv = "/usr/bin/fpv";

/* a cached reply: same id, same peer and the same request text (a reused id
 * with another command runs it), not older than CACHE_TTL_MS */
struct entry {
	char id[MAX_ID + 1];
	struct sockaddr_in peer;
	char req[MAX_REQ];
	size_t req_len;
	uint64_t when;
	char *out;
	size_t len;
	unsigned long long age;
};
static struct entry g_cache[CACHE];
static unsigned long long g_clock;

static uint64_t now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

static int valid_id(const char *s)
{
	size_t n = strlen(s);
	if (n == 0 || n > MAX_ID)
		return 0;
	for (; *s; s++)
		if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
		      (*s >= '0' && *s <= '9') || *s == '_' || *s == '-'))
			return 0;
	return 1;
}

static void send_reply(int fd, const struct sockaddr_in *peer, const char *id,
		       const char *out, size_t len)
{
	unsigned total = len ? (unsigned)((len + CHUNK - 1) / CHUNK) : 1;
	char pkt[CHUNK + 64];
	for (unsigned seq = 1; seq <= total; seq++) {
		size_t off = (size_t)(seq - 1) * CHUNK;
		size_t n = len - off < CHUNK ? len - off : CHUNK;
		int h = snprintf(pkt, sizeof pkt, MAGIC " %s %u/%u\n", id, seq, total);
		memcpy(pkt + h, out + off, n);
		sendto(fd, pkt, (size_t)h + n, 0, (const struct sockaddr *)peer, sizeof *peer);
	}
}

static struct entry *cache_find(const char *id, const struct sockaddr_in *peer,
				const char *req, size_t req_len)
{
	uint64_t now = now_ms();
	for (int i = 0; i < CACHE; i++) {
		struct entry *e = &g_cache[i];
		if (e->out && now - e->when > CACHE_TTL_MS) {
			free(e->out);           /* expired */
			e->out = NULL;
		}
		if (e->out && !strcmp(e->id, id) &&
		    e->peer.sin_addr.s_addr == peer->sin_addr.s_addr &&
		    e->peer.sin_port == peer->sin_port &&
		    e->req_len == req_len && !memcmp(e->req, req, req_len))
			return e;
	}
	return NULL;
}

static void cache_put(const char *id, const struct sockaddr_in *peer, const char *req,
		      size_t req_len, char *out, size_t len)
{
	struct entry *e = &g_cache[0];
	for (int i = 0; i < CACHE; i++) {
		if (!g_cache[i].out) {
			e = &g_cache[i];
			break;
		}
		if (g_cache[i].age < e->age)
			e = &g_cache[i];
	}
	free(e->out);
	snprintf(e->id, sizeof e->id, "%s", id);
	e->peer = *peer;
	memcpy(e->req, req, req_len);
	e->req_len = req_len;
	e->when = now_ms();
	e->out = out;
	e->len = len;
	e->age = ++g_clock;
}

/* peer: where the reply goes (the sender, or the radio path's fixed address);
 * hotspot: the request may come from a WiFi hotspot client */
static void handle(int fd, char *req, size_t n, const struct sockaddr_in *peer, int radio,
		   int hotspot)
{
	req[n] = '\0';
	char raw[MAX_REQ];              /* strtok below cuts req up */
	memcpy(raw, req, n);
	char *tok[MAX_ARGS + 3];
	int nt = 0;
	for (char *s = strtok(req, " \t\r\n"); s; s = strtok(NULL, " \t\r\n")) {
		if (nt == MAX_ARGS + 2) {
			nt = -1;
			break;
		}
		tok[nt++] = s;
	}
	if (nt < 2 || strcmp(tok[0], MAGIC) || !valid_id(tok[1]))
		return;                 /* not for us: no reply */
	const char *id = tok[1];

	struct entry *hit = cache_find(id, peer, raw, n);
	if (hit) {
		if (g_verbose)
			fprintf(stderr, "fpvd: %s repeated, cached reply\n", id);
		hit->age = ++g_clock;
		send_reply(fd, peer, id, hit->out, hit->len);
		return;
	}

	size_t len = 0;
	char *out;
	if (nt < 0)
		out = fpvcmd_error("too many arguments", &len);
	else if (nt < 3)
		out = fpvcmd_error("no command", &len);
	else if (!strcmp(tok[2], "ping")) {
		out = strdup("{\"ok\":true,\"pong\":true}");
		len = out ? strlen(out) : 0;
	} else if (radio && !radio_allowed(tok + 2, nt - 2)) {
		out = fpvcmd_error("command not allowed over the radio link", &len);
	} else if (hotspot && fpvcmd_cable_only(tok + 2, nt - 2)) {
		out = fpvcmd_error("only over the USB cable, not from the WiFi hotspot", &len);
	} else {
		if (g_verbose) {
			fprintf(stderr, "fpvd: %s from %s%s:", id, radio ? "radio" : inet_ntoa(peer->sin_addr),
				hotspot ? " (hotspot)" : "");
			for (int i = 2; i < nt; i++)
				fprintf(stderr, " %s", tok[i]);
			fputc('\n', stderr);
		}
		/* whitelist and argument check are in fpvcmd_run; fpv's own
		 * radio rules see FPV_ORIGIN (inherited by the child) */
		if (radio)
			setenv("FPV_ORIGIN", "radio", 1);
		else
			unsetenv("FPV_ORIGIN");
		out = fpvcmd_run(g_fpv, tok + 2, nt - 2, EXEC_TIMEOUT_MS, &len);
		unsetenv("FPV_ORIGIN");
	}
	if (!out)
		return;
	send_reply(fd, peer, id, out, len);
	cache_put(id, peer, raw, n, out, len);
}

/* ---- hotspot button (BOOT, on the ADC) --------------------------------- */

#define BUTTON_ADC "/sys/bus/iio/devices/iio:device0/in_voltage0_raw"
#define BUTTON_PRESSED_BELOW 300      /* 10-bit ADC: ~1023 released, ~10 pressed */
#define BUTTON_POLL_MS 200
#define SWITCH_STATUS "/tmp/switch.status"

/* 1 pressed, 0 released, -1 unreadable */
static int button_read(int fd)
{
	char b[16];
	ssize_t n = pread(fd, b, sizeof b - 1, 0);
	if (n <= 0)
		return -1;
	b[n] = 0;
	return atoi(b) < BUTTON_PRESSED_BELOW;
}

/* first word of the mode file, "" if missing */
static void read_mode(const char *path, char out[16])
{
	out[0] = 0;
	FILE *f = fopen(path, "r");
	if (!f)
		return;
	if (fscanf(f, "%15s", out) != 1)
		out[0] = 0;
	fclose(f);
}

static void switch_status(int pressed, int busy)
{
	FILE *f = fopen(SWITCH_STATUS ".tmp", "w");
	if (!f)
		return;
	fprintf(f, "switch=%s%s\n", pressed ? "pressed" : "released", busy ? " switching=1" : "");
	fclose(f);
	rename(SWITCH_STATUS ".tmp", SWITCH_STATUS);
}

static uint64_t mono_ms(void) { return now_ms(); }

static int udp_bind(const char *ip, int port)
{
	struct sockaddr_in a;
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_port = htons((uint16_t)port);
	if (port <= 0 || port > 65535 || inet_pton(AF_INET, ip, &a.sin_addr) != 1) {
		fprintf(stderr, "fpvd: bad address %s:%d\n", ip, port);
		return -1;
	}
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		perror("fpvd: socket");
		return -1;
	}
	if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) {
		fprintf(stderr, "fpvd: bind %s:%d: %s\n", ip, port, strerror(errno));
		close(fd);
		return -1;
	}
	return fd;
}

/* recvfrom that also says whether the datagram may come from a hotspot
 * client: 0 only when it arrived on the USB network or loopback */
static ssize_t recv_from(int fd, char *buf, size_t size, struct sockaddr_in *peer, int *hotspot)
{
	char ctl[CMSG_SPACE(sizeof(struct in_pktinfo))];
	struct iovec iov = { .iov_base = buf, .iov_len = size };
	struct msghdr m = {
		.msg_name = peer, .msg_namelen = sizeof *peer,
		.msg_iov = &iov, .msg_iovlen = 1,
		.msg_control = ctl, .msg_controllen = sizeof ctl,
	};
	ssize_t n = recvmsg(fd, &m, 0);
	*hotspot = 1;
	if (n <= 0 || g_all_hotspot)
		return n;
	for (struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c)) {
		if (c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_PKTINFO)
			continue;
		struct in_pktinfo pi;
		memcpy(&pi, CMSG_DATA(c), sizeof pi);
		char name[IF_NAMESIZE];
		*hotspot = !fpvcmd_cable_iface(if_indextoname((unsigned)pi.ipi_ifindex, name));
	}
	return n;
}

/* "<port>:<ip>:<port>" -> listen port + reply address */
static int parse_radio(const char *s, int *port, struct sockaddr_in *reply)
{
	char ip[32];
	int rport;
	char extra;
	if (sscanf(s, "%d:%31[0-9.]:%d%c", port, ip, &rport, &extra) != 3 ||
	    rport <= 0 || rport > 65535)
		return -1;
	memset(reply, 0, sizeof *reply);
	reply->sin_family = AF_INET;
	reply->sin_port = htons((uint16_t)rport);
	return inet_pton(AF_INET, ip, &reply->sin_addr) == 1 ? 0 : -1;
}

int main(int argc, char **argv)
{
	int port = 7000;
	const char *bind_ip = "0.0.0.0";
	const char *sw_adc = BUTTON_ADC, *sw_script = "/etc/init.d/S99fpv";
	const char *sw_mode = "/tmp/mode.status";
	int hold_ms = 2000;
	int radio_port = 0;
	struct sockaddr_in radio_reply;
	int c;
	while ((c = getopt(argc, argv, "p:b:f:vWa:H:m:x:r:h")) != -1) {
		switch (c) {
		case 'p': port = atoi(optarg); break;
		case 'b': bind_ip = optarg; break;
		case 'f': g_fpv = optarg; break;
		case 'v': g_verbose = 1; break;
		case 'W': g_all_hotspot = 1; break;
		case 'a': sw_adc = optarg; break;
		case 'H': hold_ms = atoi(optarg); break;
		case 'm': sw_mode = optarg; break;
		case 'x': sw_script = optarg; break;
		case 'r':
			if (parse_radio(optarg, &radio_port, &radio_reply) < 0) {
				fprintf(stderr, "fpvd: -r wants <port>:<reply ip>:<reply port>, got %s\n", optarg);
				return 1;
			}
			break;
		default:
			fprintf(stderr, "usage: fpvd [-p 7000] [-b 0.0.0.0] [-f /usr/bin/fpv] [-v] [-W: all hotspot]\n"
				"            [-a adc_file] [-H hold_ms] [-m mode_file] [-x /etc/init.d/S99fpv]\n"
				"            [-r port:reply_ip:reply_port]   radio path (wfb), 127.0.0.1\n");
			return c == 'h' ? 0 : 1;
		}
	}

	/* hotspot button */
	int swfd = open(sw_adc, O_RDONLY | O_CLOEXEC);
	int sw_down = swfd >= 0 ? button_read(swfd) : -1;
	if (sw_down < 0 && swfd >= 0) {
		close(swfd);
		swfd = -1;
	}
	int sw_used = sw_down > 0;      /* held since start: wait for a release first */
	uint64_t sw_since = mono_ms();
	pid_t sw_child = 0;
	if (swfd >= 0) {
		fprintf(stderr, "fpvd: hotspot button on %s\n", sw_adc);
		switch_status(sw_down, 0);
	} else {
		fprintf(stderr, "fpvd: no hotspot button (%s)\n", sw_adc);
	}

	int fd = udp_bind(bind_ip, port);
	if (fd < 0)
		return 1;
	/* the arrival interface, for the hotspot rule; without it every client
	 * counts as the hotspot */
	int on = 1;
	if (setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &on, sizeof on) < 0)
		perror("fpvd: IP_PKTINFO (every client counts as the hotspot)");
	/* radio socket: only wfb_rx on this board talks to it */
	int rfd = -1;
	if (radio_port) {
		rfd = udp_bind("127.0.0.1", radio_port);
		if (rfd < 0)
			return 1;
	}

	struct sigaction sa = { .sa_handler = on_signal };
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);
	fprintf(stderr, "fpvd: listening on %s:%d, running %s\n", bind_ip, port, g_fpv);
	if (rfd >= 0)
		fprintf(stderr, "fpvd: radio path on 127.0.0.1:%d, replies to %s:%d\n", radio_port,
			inet_ntoa(radio_reply.sin_addr), ntohs(radio_reply.sin_port));

	char buf[MAX_REQ + 1];
	while (!g_quit) {
		struct pollfd pf[2] = { { .fd = fd, .events = POLLIN }, { .fd = rfd, .events = POLLIN } };
		poll(pf, rfd >= 0 ? 2 : 1, swfd >= 0 ? BUTTON_POLL_MS : 1000);

		if (pf[0].revents & POLLIN) {
			struct sockaddr_in peer;
			int hotspot;
			ssize_t n = recv_from(fd, buf, MAX_REQ, &peer, &hotspot);
			if (n > 0)
				handle(fd, buf, (size_t)n, &peer, 0, hotspot);
		}
		if (rfd >= 0 && (pf[1].revents & POLLIN)) {
			ssize_t n = recv(rfd, buf, MAX_REQ, 0);
			if (n > 0)
				handle(rfd, buf, (size_t)n, &radio_reply, 1, 1);
		}
		if (swfd < 0)
			continue;

		if (sw_child && waitpid(sw_child, NULL, WNOHANG) == sw_child) {
			sw_child = 0;
			switch_status(sw_down, 0);
		}
		int v = button_read(swfd);
		if (v < 0)
			continue;
		if (v != sw_down) {
			sw_down = v;
			sw_since = mono_ms();
			if (!v)
				sw_used = 0;
			switch_status(sw_down, sw_child != 0);
		}
		if (!sw_down || sw_used || sw_child || mono_ms() - sw_since < (uint64_t)hold_ms)
			continue;
		sw_used = 1;
		char mode[16];
		read_mode(sw_mode, mode);
		if (!mode[0] || !strcmp(mode, "switching")) {
			fprintf(stderr, "fpvd: hotspot button ignored (mode '%s')\n", mode);
			continue;
		}
		const char *arg = strcmp(mode, "hotspot") ? "hotspot-on" : "hotspot-off";
		fprintf(stderr, "fpvd: hotspot button held: %s %s\n", sw_script, arg);
		pid_t pid = fork();
		if (pid == 0) {
			close(fd);
			if (rfd >= 0)
				close(rfd);
			execl(sw_script, sw_script, arg, (char *)NULL);
			_exit(127);
		}
		sw_child = pid > 0 ? pid : 0;
		switch_status(sw_down, sw_child != 0);
	}
	for (int i = 0; i < CACHE; i++)
		free(g_cache[i].out);
	close(fd);
	if (rfd >= 0)
		close(rfd);
	if (swfd >= 0)
		close(swfd);
	return 0;
}
