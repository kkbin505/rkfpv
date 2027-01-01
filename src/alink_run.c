#include "alink_run.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

/* wfb_tx -C command protocol (wfb-ng src/tx_cmd.h) */
#define WFB_CMD_SET_FEC   1
#define WFB_CMD_SET_RADIO 2
#define WFB_CMD_GET_FEC   3
#define WFB_CMD_GET_RADIO 4

typedef struct {
	uint8_t stbc, ldpc, short_gi, bandwidth, mcs_index, vht_mode, vht_nss;
	uint8_t more[8];        /* newer wfb-ng: subch. wfb_tx takes only its own exact size */
} __attribute__((packed)) wfb_radio_t;
#define WFB_RADIO_MIN 7

typedef struct { uint8_t k, n; } __attribute__((packed)) wfb_fec_t;

typedef struct {
	uint32_t req_id;
	uint8_t cmd_id;
	union { wfb_fec_t fec; wfb_radio_t radio; } __attribute__((packed)) u;
} __attribute__((packed)) wfb_req_t;

typedef struct {
	uint32_t req_id;
	uint32_t rc;
	union { wfb_fec_t fec; wfb_radio_t radio; } __attribute__((packed)) u;
} __attribute__((packed)) wfb_resp_t;

/* one request / reply with wfb_tx, at least `want` bytes of answer after the
 * rc (*got = how many came); returns 0, wfb_tx's rc (an errno), or -1: no reply */
static int wfb_cmd(alink_run_t *r, wfb_req_t *q, size_t arg, wfb_resp_t *resp, size_t want, size_t *got)
{
	char junk[64];
	size_t qlen = offsetof(wfb_req_t, u) + arg;
	/* late replies, and the error of a send while no wfb_tx ran */
	for (int i = 0; i < 16; i++)
		if (recv(r->cmd, junk, sizeof(junk), MSG_DONTWAIT) < 0 && errno != ECONNREFUSED)
			break;
	q->req_id = htonl(++r->req_id);
	if (send(r->cmd, q, qlen, 0) != (ssize_t)qlen)
		return -1;
	for (int i = 0; i < 16; i++) {          /* SO_RCVTIMEO bounds each wait */
		ssize_t n = recv(r->cmd, resp, sizeof(*resp), 0);
		if (n < 8)
			return -1;
		if (resp->req_id != q->req_id)
			continue;
		int rc = (int)ntohl(resp->rc);
		if (got)
			*got = (size_t)n - 8;
		return rc ? rc : (size_t)n < 8 + want ? -1 : 0;
	}
	return -1;
}

/* Brings wfb_tx to the profile's MCS, guard interval and FEC, asking first
 * what it runs: a radio restart (USB dropout, fpv restart link) or fpv set
 * mcs_index puts it back to wfb.yaml's values behind our back.
 * Returns 1 = changed something, 0 = already right, -1 = failed. */
static int apply_radio(alink_run_t *r, const alink_profile_t *p)
{
	wfb_req_t q = { .cmd_id = WFB_CMD_GET_FEC };
	wfb_resp_t resp;
	const char *what = "FEC";
	size_t len = 0;
	int done = 0;

	int rc = wfb_cmd(r, &q, 0, &resp, sizeof(wfb_fec_t), NULL);
	if (rc == 0 && (resp.u.fec.k != p->fec_k || resp.u.fec.n != p->fec_n)) {
		q.cmd_id = WFB_CMD_SET_FEC;
		q.u.fec = (wfb_fec_t){ (uint8_t)p->fec_k, (uint8_t)p->fec_n };
		rc = wfb_cmd(r, &q, sizeof(wfb_fec_t), &resp, 0, NULL);
		done = 1;
	}
	if (rc == 0) {
		what = "MCS";
		q.cmd_id = WFB_CMD_GET_RADIO;
		rc = wfb_cmd(r, &q, 0, &resp, WFB_RADIO_MIN, &len);
	}
	if (rc == 0 && (resp.u.radio.mcs_index != p->mcs || !resp.u.radio.short_gi != !p->short_gi)) {
		/* keep the rest as wfb.sh started wfb_tx, and its size */
		q.cmd_id = WFB_CMD_SET_RADIO;
		q.u.radio = resp.u.radio;
		q.u.radio.mcs_index = (uint8_t)p->mcs;
		q.u.radio.short_gi = (uint8_t)p->short_gi;
		rc = wfb_cmd(r, &q, len, &resp, 0, NULL);
		done = 1;
	}
	if (rc) {
		if (!r->cmd_err)
			fprintf(stderr, "alink: %s for MCS %d FEC %d/%d: %s, trying again every second\n", what,
				p->mcs, p->fec_k, p->fec_n, rc < 0 ? "no reply from wfb_tx" : strerror(rc));
		r->cmd_err = 1;
		return -1;
	}
	r->cmd_err = 0;
	return done;
}

static int profiles_load(const rkfpv_config_t *c, alink_profile_t *p)
{
	char err[160], warn[512];
	int n = alink_load_profiles(c->alink_profiles, p, ALINK_MAX_PROFILES,
				    err, sizeof(err), warn, sizeof(warn));
	if (n >= 0 && warn[0])
		fprintf(stderr, "alink: capped: %s\n", warn);
	else if (n < 0)
		fprintf(stderr, "alink: %s: %s\n", c->alink_profiles, err);
	return n;
}

int alink_run_open(alink_run_t *r, const rkfpv_config_t *c, alink_ops_t ops)
{
	alink_profile_t p[ALINK_MAX_PROFILES];
	memset(r, 0, sizeof(*r));
	r->sock = r->cmd = -1;
	r->ops = ops;
	r->flag = ALINK_FLAG;
	r->cong_logged = 0;
	if (!c->alink_port)
		return -1;
	int n = profiles_load(c, p);
	if (n < 0) {
		fprintf(stderr, "alink: adaptive link off\n");
		return -1;
	}
	alink_init(&r->a, p, n, c->alink_fallback_ms, c->alink_keyframe);
	r->a.signal = c->alink_signal;

	struct sockaddr_in sa;
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	sa.sin_port = htons(c->alink_port);
	r->sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (r->sock < 0 || bind(r->sock, (struct sockaddr *)&sa, sizeof(sa))) {
		fprintf(stderr, "alink: udp %d: %s, adaptive link off\n", c->alink_port, strerror(errno));
		alink_run_close(r);
		return -1;
	}

	sa.sin_port = htons(c->wfb_cmd_port);
	/* loopback answers in well under 1 ms; the video waits meanwhile */
	struct timeval tv = { 0, 20000 };
	r->cmd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (r->cmd < 0 || connect(r->cmd, (struct sockaddr *)&sa, sizeof(sa)) ||
	    setsockopt(r->cmd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv))) {
		fprintf(stderr, "alink: wfb_tx command socket: %s\n", strerror(errno));
		alink_run_close(r);
		return -1;
	}
	r->on = 1;
	fprintf(stderr, "alink: %d profiles from %s, listening on udp %d\n",
		n, c->alink_profiles, c->alink_port);
	return 0;
}

void alink_run_close(alink_run_t *r)
{
	if (r->sock >= 0) close(r->sock);
	if (r->cmd >= 0) close(r->cmd);
	r->sock = r->cmd = -1;
	r->on = 0;
}

static int profile_kbps(const rkfpv_config_t *c, const alink_profile_t *p)
{
	int cap = c->alink_max_bitrate ? c->alink_max_bitrate : c->bitrate_kbps;
	return p->bitrate < cap ? p->bitrate : cap;
}

/* kbps is what the profile wants; the back-off may hold it lower */
static void set_kbps(alink_run_t *r, const rkfpv_config_t *c, int kbps)
{
	r->target = kbps;
	if (c->tx_backoff)
		kbps = txcong_limit(&r->cong, kbps);
	if (kbps == (r->kbps ? r->kbps : c->bitrate_kbps)) {
		r->kbps = kbps;
		return;
	}
	if (r->ops.set_kbps(r->ops.ctx, kbps) == 0)
		r->kbps = kbps;
	else
		fprintf(stderr, "alink: bitrate %d failed\n", kbps);
}

static void act(alink_run_t *r, const rkfpv_config_t *c, const alink_action_t *x, uint64_t now)
{
	if (x->keyframe && !x->change)
		r->ops.idr(r->ops.ctx, 0);
	if (!x->change)
		return;
	const alink_profile_t *p = &r->a.prof[x->to];
	int kbps = profile_kbps(c, p);
	if (x->from >= 0 && p->mcs > r->a.prof[x->from].mcs)
		txcong_reset(&r->cong);         /* more room now */
	/* the bitrate never exceeds what the link carries in between: lower it
	 * before slowing the radio, raise it after speeding the radio up */
	int down = kbps < (r->target ? r->target : c->bitrate_kbps);
	if (down)
		set_kbps(r, c, kbps);
	/* radio refused: stay at the lower bitrate, poll tries again */
	if (apply_radio(r, p) >= 0 && !down)
		set_kbps(r, c, kbps);
	r->check_ms = now + ALINK_CHECK_MS;
	if (x->keyframe)                        /* at the new MCS and bitrate */
		r->ops.idr(r->ops.ctx, !strcmp(x->why, "fallback"));
	fprintf(stderr, "alink: %s (snr %d dB, lost %d, fec %d, score %d) -> %d-%d: mcs %d %s gi, fec %d/%d, %d kbps%s\n",
		x->why ? x->why : "?", r->a.last_snr, r->a.last_lost, r->a.last_fec,
		r->a.last_score, p->lo, p->hi, p->mcs, p->short_gi ? "short" : "long",
		p->fec_k, p->fec_n, kbps, p->lo <= 999 ? " (no reports from the ground: fallback)" : "");
}

void alink_run_reload(alink_run_t *r, rkfpv_config_t *c, const rkfpv_config_t *n)
{
	alink_profile_t p[ALINK_MAX_PROFILES];

	c->alink_max_bitrate = n->alink_max_bitrate;
	c->alink_fallback_ms = n->alink_fallback_ms;
	c->alink_keyframe = n->alink_keyframe;
	c->alink_signal = n->alink_signal;
	c->tx_backoff = n->tx_backoff;
	r->kbps = r->target = 0;
	txcong_reset(&r->cong);
	snprintf(c->alink_profiles, sizeof(c->alink_profiles), "%s", n->alink_profiles);
	if (!r->on)
		return;
	int np = profiles_load(c, p);
	if (np <= 0) {                  /* bad table: keep the running one */
		np = r->a.nprof;
		memcpy(p, r->a.prof, sizeof(*p) * np);
	}
	alink_reconfigure(&r->a, p, np, c->alink_fallback_ms, c->alink_keyframe);
	r->a.signal = c->alink_signal;
}

/* link_control went from alink to none: wfb.sh has started wfb_tx with
 * wfb.yaml's MCS and FEC, the bitrate is ours to put back */
static int switched_off(alink_run_t *r, const rkfpv_config_t *c)
{
	if (!r->flag_seen && !r->a.have_msg)
		return 0;
	if (access(r->flag, F_OK) == 0) {
		r->flag_seen = 1;
		return 0;
	}
	if (!r->flag_seen)              /* a bench sender without wfb.sh */
		return 0;
	r->flag_seen = 0;
	if (r->kbps && r->kbps != c->bitrate_kbps && r->ops.set_kbps(r->ops.ctx, c->bitrate_kbps))
		fprintf(stderr, "alink: bitrate %d failed\n", c->bitrate_kbps);
	r->kbps = r->target = 0;
	txcong_reset(&r->cong);
	r->cmd_err = 0;
	int sig = r->a.signal;
	alink_profile_t p[ALINK_MAX_PROFILES];
	int n = r->a.nprof;
	memcpy(p, r->a.prof, sizeof(*p) * n);
	alink_init(&r->a, p, n, c->alink_fallback_ms, c->alink_keyframe);
	r->a.signal = sig;
	fprintf(stderr, "alink: switched off, back to %d kbps and wfb.yaml's MCS and FEC\n", c->bitrate_kbps);
	return 1;
}

/* tx_dropped of the wfb interface, -1 = no adapter */
static long long tx_dropped(const alink_run_t *r)
{
	char dev[32] = "", path[96];
	long long v = -1;
	FILE *f;

	if (!r->drop_path) {
		if (!(f = fopen(ALINK_DEV_FILE, "re")))
			return -1;
		if (fscanf(f, "%31s", dev) != 1 || strchr(dev, '/'))
			dev[0] = '\0';
		fclose(f);
		if (!dev[0])
			return -1;
		snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/tx_dropped", dev);
	}
	if (!(f = fopen(r->drop_path ? r->drop_path : path, "re")))
		return -1;
	if (fscanf(f, "%lld", &v) != 1)
		v = -1;
	fclose(f);
	return v;
}

static void backoff(alink_run_t *r, const rkfpv_config_t *c, uint64_t now)
{
	if (now < r->cong_ms)
		return;
	r->cong_ms = now + TXCONG_PERIOD_MS;
	int target = r->target ? r->target : c->bitrate_kbps;
	int was = r->cong.cap;
	unsigned long cuts = r->cong.cuts;
	/* counted with tx_backoff = 0 too: message() needs to know */
	if (!txcong_step(&r->cong, tx_dropped(r), target, now) || !c->tx_backoff)
		return;
	set_kbps(r, c, target);
	/* the way down and the end, not every step up */
	if (r->cong.cuts != cuts)
		fprintf(stderr, "alink: the radio cannot send it all (%lu packets dropped): %d kbps\n",
			r->cong.drops - r->cong_logged, txcong_limit(&r->cong, target));
	else if (was && !r->cong.cap)
		fprintf(stderr, "alink: the radio keeps up again: %d kbps\n", target);
	r->cong_logged = r->cong.drops;
}

static void message(alink_run_t *r, const rkfpv_config_t *c, alink_msg_t *m, uint64_t now)
{
	alink_action_t x;
	/* our own drops: a slower MCS would only make them worse */
	if (m->lost > 0 && txcong_recent(&r->cong, now, ALINK_OWN_LOSS_MS))
		m->lost = 0;
	r->a.max_kbps = r->kbps ? r->kbps : c->bitrate_kbps;
	alink_on_msg(&r->a, m, now, &x);
	act(r, c, &x, now);
}

void alink_run_poll(alink_run_t *r, const rkfpv_config_t *c, uint64_t now)
{
	uint8_t buf[4096];
	alink_action_t x;
	ssize_t n;

	if (r->on && switched_off(r, c))         /* before anything touches wfb_tx */
		return;
	backoff(r, c, now);
	if (!r->on)
		return;
	for (int i = 0; i < 32 && (n = recv(r->sock, buf, sizeof(buf), MSG_DONTWAIT)) >= 0; i++) {
		const uint8_t *pl;
		size_t pll, off = 0;
		alink_msg_t m;
		int k;
		if (alink_framed(buf, (size_t)n)) {     /* sent straight to alink_port */
			if (alink_parse(buf, (size_t)n, &m) == 0)
				message(r, c, &m, now);
			continue;
		}
		/* a wfb_tun batch; empty datagrams are the tunnel's keepalive */
		while ((k = alink_tun_next(buf, (size_t)n, &off, ALINK_PORT, &pl, &pll)) == 1)
			if (alink_parse(pl, pll, &m) == 0)
				message(r, c, &m, now);
		/* not a batch either: unframed text (a test sender) */
		if (k < 0 && off == 0 && alink_parse(buf, (size_t)n, &m) == 0)
			message(r, c, &m, now);
	}
	alink_tick(&r->a, now, &x);
	act(r, c, &x, now);

	if (r->a.cur >= 0 && !r->a.paused && now >= r->check_ms) {
		const alink_profile_t *p = &r->a.prof[r->a.cur];
		int bad = r->cmd_err;
		r->check_ms = now + ALINK_CHECK_MS;
		int d = apply_radio(r, p);
		if (d >= 0)             /* a raise that waited for the radio */
			set_kbps(r, c, profile_kbps(c, p));
		if (d > 0 || (d == 0 && bad))
			fprintf(stderr, "alink: wfb_tx had other settings (restarted?): back to mcs %d, fec %d/%d\n",
				p->mcs, p->fec_k, p->fec_n);
	}
}

void alink_run_stats(const alink_run_t *r, const rkfpv_config_t *c, uint64_t now)
{
	const alink_t *a = &r->a;
	if (r->cong.cap && c->tx_backoff)
		fprintf(stderr, "alink: backed off to %d of %d kbps, %lu packets dropped by the radio so far\n",
			r->cong.cap, r->target ? r->target : c->bitrate_kbps, r->cong.drops);
	if (!r->on || !a->have_msg || a->cur < 0)
		return;
	fprintf(stderr, "alink: snr %d dB, lost %d, fec %d, score %d, %d-%d, mcs %d%s, %d kbps, %lu loss steps, %lu reports, last %llu ms ago\n",
		a->last_snr, a->last_lost, a->last_fec, a->last_score, a->prof[a->cur].lo, a->prof[a->cur].hi,
		a->prof[a->cur].mcs, r->cmd_err ? " (not applied)" : "", r->kbps ? r->kbps : c->bitrate_kbps,
		a->loss_steps, a->msgs, (unsigned long long)(now - a->last_msg_ms));
}

void alink_run_osd(const alink_run_t *r, const rkfpv_config_t *c, uint64_t now, char *buf, size_t len)
{
	const alink_t *a = &r->a;
	int kbps = r->kbps ? r->kbps : c->bitrate_kbps;
	int full = c->tx_backoff && r->cong.cap;

	buf[0] = '\0';
	if (!r->on || !a->have_msg || a->cur < 0) {
		if (full)
			snprintf(buf, len, "TX FULL %d.%dM", kbps / 1000, kbps % 1000 / 100);
		else if (r->on && access(r->flag, F_OK) == 0)
			snprintf(buf, len, "ALINK NO GS");
		return;
	}
	const alink_profile_t *p = &a->prof[a->cur];
	char mcs[8] = "--", tail[16];
	if (!r->cmd_err)
		snprintf(mcs, sizeof(mcs), "%d", p->mcs);
	if (now - a->last_msg_ms > (uint64_t)a->fallback_ms)
		snprintf(tail, sizeof(tail), "NO GS");
	else if (full)
		snprintf(tail, sizeof(tail), "TX FULL");
	else
		snprintf(tail, sizeof(tail), "%d/%d", p->fec_k, p->fec_n);
	snprintf(buf, len, "MCS%s %d.%dM %s", mcs, kbps / 1000, kbps % 1000 / 100, tail);
}
