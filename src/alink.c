#include "alink.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* ---- wfb_tun batch -> UDP payload ------------------------------------- */

int alink_tun_next(const uint8_t *b, size_t len, size_t *off, uint16_t dport,
		   const uint8_t **pl, size_t *pll)
{
	while (*off < len) {
		if (*off + 2 > len)
			return -1;
		size_t plen = be16(b + *off);
		const uint8_t *ip = b + *off + 2;
		if (*off + 2 + plen > len)
			return -1;
		*off += 2 + plen;

		if (plen < 20 || ip[0] >> 4 != 4)
			continue;                       /* not IPv4 */
		size_t ihl = (size_t)(ip[0] & 15) * 4;
		size_t tot = be16(ip + 2);
		if (ihl < 20 || tot < ihl + 8 || tot > plen)
			continue;
		if (ip[9] != 17 || (be16(ip + 6) & 0x3fff))
			continue;                       /* not UDP, or a fragment */
		const uint8_t *udp = ip + ihl;
		size_t ulen = be16(udp + 4);
		if (be16(udp + 2) != dport || ulen < 8 || ihl + ulen > tot)
			continue;
		*pl = udp + 8;
		*pll = ulen - 8;
		return 1;
	}
	return 0;
}

/* ---- ground message --------------------------------------------------- */

int alink_framed(const uint8_t *p, size_t len)
{
	return len > 4 && be32(p) == len - 4;
}

static char *trim(char *s)
{
	while (isspace((unsigned char)*s))
		s++;
	char *e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = '\0';
	return s;
}

static int to_int(const char *s, long *out)
{
	char *end;
	double d = strtod(s, &end);          /* PixelPilot sends SNR as "24.000000" */
	if (end == s || *end)
		return -1;
	*out = (long)(d < 0 ? d - 0.5 : d + 0.5);
	return 0;
}

int alink_parse(const uint8_t *p, size_t len, alink_msg_t *m)
{
	char buf[256];
	memset(m, 0, sizeof(*m));
	if (len >= 4 && be32(p) == len - 4) {   /* length prefix */
		p += 4;
		len -= 4;
	}
	if (len == 0 || len >= sizeof(buf))
		return -1;
	memcpy(buf, p, len);
	buf[len] = '\0';
	if (memchr(buf, '\0', len))
		return -1;

	char *s = trim(buf);
	if (!strncmp(s, "special:", 8)) {
		s += 8;
		m->type = !strncmp(s, "pause_adaptive", 14) ? ALINK_MSG_PAUSE
			: !strncmp(s, "resume_adaptive", 15) ? ALINK_MSG_RESUME
			: ALINK_MSG_OTHER;
		return 0;
	}

	char *f[12];
	int n = 0;
	for (char *t = s; n < 12; ) {
		f[n++] = t;
		char *c = strchr(t, ':');
		if (!c)
			break;
		*c = '\0';
		t = c + 1;
	}
	if (n < 2)
		return -1;
	long v[10] = { 0 };
	v[5] = -101;                         /* rssi unknown */
	for (int i = 0; i < n && i < 10; i++) {
		char *t = trim(f[i]);
		if (!*t)
			continue;
		if (to_int(t, &v[i]))
			return -1;
	}
	if (n < 2 || !*trim(f[1]))
		return -1;
	m->type = ALINK_MSG_SCORE;
	m->ts = v[0];
	m->score = (int)v[1];
	m->fec_rec = (int)v[3];
	m->lost = (int)v[4];
	m->rssi = (int)v[5];
	m->snr = (int)v[6];
	m->ants = (int)v[7];
	m->penalty = (int)v[8];
	m->fec_change = (int)v[9];
	if (n > 10) {
		/* PixelPilot ends every message with "\n", so an empty request is
		 * ":\n": only a short alphanumeric code counts */
		char *c = trim(f[10]);
		size_t cl = strlen(c), i;
		for (i = 0; i < cl && isalnum((unsigned char)c[i]); i++)
			;
		if (cl > 0 && cl < sizeof(m->idr) && i == cl)
			memcpy(m->idr, c, cl + 1);
	}
	return 0;
}

/* ---- profile table ---------------------------------------------------- */

int alink_capacity_kbps(int mcs, int short_gi, int bw, int fec_k, int fec_n)
{
	/* HT single stream PHY rates, kbit/s, long GI */
	static const int r20[8] = { 6500, 13000, 19500, 26000, 39000, 52000, 58500, 65000 };
	static const int r40[8] = { 13500, 27000, 40500, 54000, 81000, 108000, 121500, 135000 };
	if (mcs < 0 || mcs > 7 || fec_k < 1 || fec_n < fec_k)
		return 0;
	long r = bw == 40 ? r40[mcs] : r20[mcs];
	if (short_gi)
		r = r * 10 / 9;
	/* half the PHY rate is what wfb-ng gets through in practice (OpenIPC:
	 * MCS 2 / 20 MHz / FEC 8/12 carries about 6 Mbps) */
	return (int)(r / 2 * fec_k / fec_n);
}

static int cmp_lo(const void *a, const void *b)
{
	return ((const alink_profile_t *)a)->lo - ((const alink_profile_t *)b)->lo;
}

int alink_parse_profiles(const char *text, alink_profile_t *p, int max,
			 char *err, size_t errlen, char *warn, size_t warnlen)
{
	int n = 0, lineno = 0;
	err[0] = '\0';
	if (warnlen)
		warn[0] = '\0';
	while (*text) {
		char line[256];
		size_t l = strcspn(text, "\n");
		snprintf(line, sizeof(line), "%.*s", (int)(l < sizeof(line) ? l : sizeof(line) - 1), text);
		text += l + (text[l] == '\n');
		lineno++;
		char *h = strchr(line, '#');
		if (h)
			*h = '\0';
		char *s = trim(line);
		if (!*s)
			continue;
		if (n == max) {
			snprintf(err, errlen, "line %d: more than %d profiles", lineno, max);
			return -1;
		}
		alink_profile_t *q = &p[n];
		char gi[16];
		float gop;
		memset(q, 0, sizeof(*q));
		if (sscanf(s, "%d - %d %15s %d %d %d %d %f %d %15s %d %d",
			   &q->lo, &q->hi, gi, &q->mcs, &q->fec_k, &q->fec_n,
			   &q->bitrate, &gop, &q->power, q->roi, &q->bw, &q->qp_delta) != 12) {
			snprintf(err, errlen, "line %d: expected 12 fields "
				 "(lo - hi gi mcs fecK fecN bitrate gop power roi bw qpDelta)", lineno);
			return -1;
		}
		q->gop = (int)gop;
		if (!strcmp(gi, "long"))
			q->short_gi = 0;
		else if (!strcmp(gi, "short"))
			q->short_gi = 1;
		else {
			snprintf(err, errlen, "line %d: gi '%s' is not long or short", lineno, gi);
			return -1;
		}
		if (q->lo > q->hi || q->mcs < 0 || q->mcs > 7 || q->fec_k < 1 ||
		    q->fec_n < q->fec_k || q->fec_n > 32 || q->bitrate < 100 ||
		    q->bitrate > 50000 || (q->bw != 20 && q->bw != 40)) {
			snprintf(err, errlen, "line %d: value out of range "
				 "(mcs 0-7, 1 <= fecK <= fecN <= 32, bitrate 100-50000, bw 20/40)", lineno);
			return -1;
		}
		n++;
	}
	if (n == 0) {
		snprintf(err, errlen, "no profiles");
		return -1;
	}
	qsort(p, n, sizeof(*p), cmp_lo);
	if (p[0].lo > 999 || p[n - 1].hi < 2000) {
		snprintf(err, errlen, "profiles must cover 999 (fallback) to 2000");
		return -1;
	}
	for (int i = 1; i < n; i++)
		if (p[i].lo != p[i - 1].hi + 1) {
			snprintf(err, errlen, "gap or overlap between %d-%d and %d-%d",
				 p[i - 1].lo, p[i - 1].hi, p[i].lo, p[i].hi);
			return -1;
		}
	for (int i = 0; i < n; i++) {
		int cap = alink_capacity_kbps(p[i].mcs, p[i].short_gi, p[i].bw, p[i].fec_k, p[i].fec_n);
		if (p[i].bitrate > cap) {
			size_t wl = strlen(warn);
			if (warnlen > wl)
				snprintf(warn + wl, warnlen - wl, "%s%d-%d: %d kbps > %d for MCS %d FEC %d/%d, using %d",
					 wl ? "; " : "", p[i].lo, p[i].hi, p[i].bitrate, cap,
					 p[i].mcs, p[i].fec_k, p[i].fec_n, cap);
			p[i].bitrate = cap;
		}
	}
	return n;
}

int alink_load_profiles(const char *path, alink_profile_t *p, int max,
			char *err, size_t errlen, char *warn, size_t warnlen)
{
	char text[4096];
	FILE *f = fopen(path, "r");
	if (!f) {
		snprintf(err, errlen, "cannot open %s", path);
		return -1;
	}
	size_t n = fread(text, 1, sizeof(text) - 1, f);
	int big = !feof(f);
	fclose(f);
	if (big) {
		snprintf(err, errlen, "%s is larger than %zu bytes", path, sizeof(text) - 1);
		return -1;
	}
	text[n] = '\0';
	return alink_parse_profiles(text, p, max, err, errlen, warn, warnlen);
}

/* ---- controller ------------------------------------------------------- */

int alink_find(const alink_t *a, int score)
{
	if (score < a->prof[0].lo)
		return 0;
	for (int i = 0; i < a->nprof; i++)
		if (score <= a->prof[i].hi)
			return i;
	return a->nprof - 1;
}

void alink_reconfigure(alink_t *a, const alink_profile_t *p, int n, int fallback_ms, int keyframe)
{
	memcpy(a->prof, p, sizeof(*p) * n);
	a->nprof = n;
	a->fallback_ms = fallback_ms;
	a->keyframe = keyframe;
	a->cur = -1;             /* the encoder was just reset: apply again */
	a->up_since_ms = 0;
	a->quiet_from = 0;
	a->loss_sum = 0;
	a->loss_run_ms = a->loss_step_ms = a->noisy_ms = 0;
	memset(a->bar_until_ms, 0, sizeof(a->bar_until_ms));
	memset(a->bar_ms, 0, sizeof(a->bar_ms));
}

void alink_init(alink_t *a, const alink_profile_t *p, int n, int fallback_ms, int keyframe)
{
	memset(a, 0, sizeof(*a));
	alink_reconfigure(a, p, n, fallback_ms, keyframe);
}

int alink_snr_score(int snr_db)
{
	int s = 1000 + ALINK_SNR_SCALE * snr_db;
	return s < 1000 ? 1000 : s > 2000 ? 2000 : s;
}

static void change(alink_t *a, int to, uint64_t now, alink_action_t *act, const char *why)
{
	act->change = 1;
	act->why = why;
	act->from = a->cur;
	act->to = to;
	a->cur = to;
	a->quiet_from = 0;
	a->last_change_ms = now;
	a->up_since_ms = 0;
}

/* the current row lost packets: keep off it for a while */
static void bar(alink_t *a, uint64_t now)
{
	int i = a->cur;
	int again = a->bar_ms[i] && now < a->bar_until_ms[i] + ALINK_BAR_AGAIN_MS;
	a->bar_ms[i] = !again ? ALINK_BAR_MS
		: a->bar_ms[i] * 2 > ALINK_BAR_MAX_MS ? ALINK_BAR_MAX_MS : a->bar_ms[i] * 2;
	a->bar_until_ms[i] = now + a->bar_ms[i];
}

/* Brings the report's counts to "in the last second", what the limits are
 * for. dt = since the report before. */
static void last_second(alink_t *a, const alink_msg_t *m, uint64_t now, uint64_t dt, int *lost, int *fec)
{
	int busy = m->lost > 0 || m->fec_rec > 0, n = 0;

	if (dt > ALINK_PULSE_MS)
		a->count_since_ms = 0;          /* its start or end was not seen */
	if (busy && !a->count_since_ms && dt && dt <= ALINK_PULSE_MS && !a->last_busy)
		a->count_since_ms = now;
	if (!busy && a->count_since_ms) {
		uint64_t t = now - a->count_since_ms;
		if (t <= ALINK_PULSE_MS)
			a->short_counts += a->short_counts < 5;
		else if (a->short_counts && t >= 900)
			a->short_counts--;
		a->count_since_ms = 0;
	}
	a->last_busy = busy;

	for (int i = 0; i < a->nrecent; i++)
		if (now - a->recent[i].ms < 1000)
			a->recent[n++] = a->recent[i];
	if (n == ALINK_RECENT)
		memmove(a->recent, a->recent + 1, sizeof(a->recent[0]) * --n);
	a->recent[n].ms = now;
	a->recent[n].lost = m->lost;
	a->recent[n++].fec = m->fec_rec;
	a->nrecent = n;

	*lost = m->lost;
	*fec = m->fec_rec;
	if (a->short_counts >= 2)
		for (int i = 0; i < n - 1; i++) {
			*lost += a->recent[i].lost;
			*fec += a->recent[i].fec;
		}
}

/* counts the losses of the last second, dt after the report before; in_report:
 * this report has some itself.
 * 2 = a large share at once, 1 = too many for this row, 0 = a few lately,
 * -1 = none worth mentioning */
static int losses(alink_t *a, int lost, int in_report, uint64_t now, uint64_t dt)
{
	const alink_profile_t *p = &a->prof[a->cur];
	int kbps = a->max_kbps > 0 && a->max_kbps < p->bitrate ? a->max_kbps : p->bitrate;
	double rate = kbps * 1000.0 / ALINK_PKT_BITS;    /* packets per second */
	double limit = rate * ALINK_LOSS_PCT / 100 * ALINK_LOSS_WIN_MS / 1000;

	if (a->loss_step_ms && now - a->loss_step_ms < ALINK_LOSS_HOLD_MS)
		return lost > 0 ? 0 : -1;
	if (dt > 500) {                                  /* reports were missing: */
		dt = 500;                                /* not "in every report" */
		a->loss_run_ms = 0;
	}
	a->loss_sum += lost * (dt / 1000.0) - a->loss_sum * dt / ALINK_LOSS_WIN_MS;
	if (!in_report)
		a->loss_run_ms = 0;
	else if (!a->loss_run_ms)
		a->loss_run_ms = now;
	if (lost > 0 && lost >= rate * ALINK_LOSS_NOW_PCT / 100)
		return 2;
	if (lost > 0 && (a->loss_sum >= limit || (a->loss_run_ms && now - a->loss_run_ms >= ALINK_LOSS_RUN_MS)))
		return 1;
	return a->loss_sum >= limit / 2 ? 0 : -1;
}

static int in_fallback(const alink_t *a, uint64_t now)
{
	return a->have_msg && now - a->last_msg_ms > (uint64_t)a->fallback_ms;
}

void alink_on_msg(alink_t *a, const alink_msg_t *m, uint64_t now, alink_action_t *act)
{
	int was_lost = !a->have_msg || in_fallback(a, now);
	uint64_t dt = a->have_msg ? now - a->last_msg_ms : 0;
	memset(act, 0, sizeof(*act));
	a->msgs++;
	a->last_msg_ms = now;
	if (m->type == ALINK_MSG_PAUSE) { a->paused = 1; return; }
	if (m->type == ALINK_MSG_RESUME) { a->paused = 0; return; }
	if (m->type != ALINK_MSG_SCORE)
		return;

	if (a->keyframe && m->idr[0] && strcmp(m->idr, a->last_idr) &&
	    (!a->last_idr_ms || now - a->last_idr_ms >= ALINK_IDR_MIN_MS)) {
		act->keyframe = 1;
		memcpy(a->last_idr, m->idr, sizeof(a->last_idr));
		a->last_idr_ms = now;
	}
	if (a->paused)
		return;

	int lost, fec;
	last_second(a, m, now, dt, &lost, &fec);
	a->last_snr = m->snr;
	a->last_lost = lost;
	a->last_fec = fec;
	int by_snr = a->signal == ALINK_SIG_SNR && m->snr > 0;
	int s = by_snr ? alink_snr_score(m->snr)
		: m->score < 1000 ? 1000 : m->score > 2000 ? 2000 : m->score;
	const char *why = by_snr ? "snr" : "score";
	a->last_score = s;
	if (was_lost)
		a->smoothed = s;
	else
		a->smoothed += (s > a->smoothed ? ALINK_SMOOTH_UP : ALINK_SMOOTH_DOWN) * (s - a->smoothed);
	a->have_msg = 1;

	int v = (int)(a->smoothed + 0.5);
	int to = alink_find(a, v);
	if (a->cur < 0) {                    /* first message, or after SIGHUP */
		change(a, to, now, act, "start");
		return;
	}
	int fast = now - a->last_change_ms >= ALINK_MIN_CHANGE_MS;

	/* lost packets: the picture broke up. One row down, whatever the signal
	 * says, if it was more than a hole now and then. Not into the
	 * fallback row: that one is for "no reports".
	 * Once below the row the signal is good for, only a large loss goes
	 * further down: a slower MCS keeps the channel busy longer, so what
	 * comes from interference gets worse there, not better. */
	int loss = losses(a, lost, m->lost > 0, now, dt);
	int below = a->cur < to;
	if (loss > below) {
		int down = to < a->cur ? to : a->cur - 1;
		a->up_since_ms = 0;
		if (down >= 0 && a->prof[down].hi >= 1000) {
			a->loss_steps++;
			a->loss_step_ms = now;
			a->loss_sum = 0;
			a->loss_run_ms = 0;
			bar(a, now);
			change(a, down, now, act, "lost");
			/* the SNR still says the old row: start from the new one */
			if (a->smoothed > a->prof[down].hi)
				a->smoothed = a->prof[down].hi;
			return;
		}
	}
	if (to < a->cur) {                   /* worse: at once */
		a->up_since_ms = 0;
		if (fast)
			change(a, to, now, act, why);
		return;
	}
	/* better: only past a margin into the next row, without much loss or many
	 * repairs, and after it has lasted a while (shorter out of fallback).
	 * Losses that do not end hold it longer, not for ever: this slower row
	 * does not cure them. The bar below spaces the tries. */
	if (loss >= 0 || fec > ALINK_FEC_HOLD)
		a->noisy_ms = now;
	if (by_snr)
		to = alink_find(a, v - ALINK_UP_MARGIN_DB * ALINK_SNR_SCALE);
	/* after a gap in the reports: back to the row it had, if the signal is
	 * still good for it, without the margin and the long wait */
	int fallback = a->prof[a->cur].lo <= 999 || a->quiet_from > a->cur;
	if (a->quiet_from > to && alink_find(a, v) >= a->quiet_from)
		to = a->quiet_from;
	for (int i = a->cur + 1; i <= to; i++)
		if (now < a->bar_until_ms[i])
			to = i - 1;
	if (to <= a->cur || (!fallback && loss > 1)) {
		a->up_since_ms = 0;
		return;
	}
	uint64_t hold = fallback ? ALINK_HOLD_FALLBACK_MS
		: a->noisy_ms && now - a->noisy_ms < ALINK_HOLD_UP_MS ? ALINK_HOLD_NOISY_MS : ALINK_HOLD_UP_MS;
	if (!a->up_since_ms)
		a->up_since_ms = now;
	if (now - a->up_since_ms >= hold && fast) {
		a->loss_sum = 0;             /* the old row's */
		a->loss_run_ms = 0;
		change(a, to, now, act, why);
	}
}

void alink_tick(alink_t *a, uint64_t now, alink_action_t *act)
{
	memset(act, 0, sizeof(*act));
	if (a->paused || !in_fallback(a, now))
		return;
	/* two steps: maybe only a few reports were lost, so one row first */
	int fb = alink_find(a, 999);
	int to = fb;
	if (now - a->last_msg_ms <= 2 * (uint64_t)a->fallback_ms) {
		if (a->quiet_from)
			return;                  /* done that */
		if (a->cur > fb + 1)
			to = a->cur - 1;
		else if (a->cur > fb)
			return;                  /* the lowest real row */
	}
	if (a->cur == to)
		return;
	int mcs = a->cur >= 0 ? a->prof[a->cur].mcs : 0;
	int from = a->quiet_from ? a->quiet_from : a->cur;
	change(a, to, now, act, "fallback");
	a->quiet_from = from > 0 ? from : 0;
	/* the ground may have lost the picture and cannot ask: a keyframe, for
	 * the slower MCS to carry. Not when it was that slow already: with the
	 * link at its limit a big frame only hurts. */
	if (a->keyframe && mcs > a->prof[to].mcs) {
		act->keyframe = 1;
		a->last_idr_ms = now;
	}
}
