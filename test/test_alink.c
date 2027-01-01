/* Host tests for src/alink.c: ground messages (OpenIPC alink_gs and
 * PixelPilot as their sources format them), wfb_tun batches, the profile
 * table, and the controller on a fake clock.
 *   test_alink files/txprofiles.conf */
#include "alink.h"

#include <stdio.h>
#include <string.h>

static int fails, total;
#define CHECK(c) do { total++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* 4-byte big-endian length + text, as alink_gs and PixelPilot send it */
static size_t framed(uint8_t *out, const char *text)
{
	size_t n = strlen(text);
	out[0] = n >> 24; out[1] = n >> 16; out[2] = n >> 8; out[3] = n;
	memcpy(out + 4, text, n);
	return n + 4;
}

/* IPv4/UDP packet to dport carrying payload; returns its length */
static size_t ipv4_udp(uint8_t *p, uint16_t dport, const uint8_t *pl, size_t n, int frag)
{
	size_t tot = 20 + 8 + n;
	memset(p, 0, 28);
	p[0] = 0x45;
	p[2] = tot >> 8; p[3] = tot;
	if (frag) p[6] = 0x20;          /* more fragments */
	p[8] = 64; p[9] = 17;
	p[12] = 10; p[13] = 5; p[15] = 1;    /* 10.5.0.1 -> 10.5.0.10 */
	p[16] = 10; p[17] = 5; p[19] = 10;
	p[20] = 0x9c; p[21] = 0x40;          /* sport 40000 */
	p[22] = dport >> 8; p[23] = dport;
	p[24] = (8 + n) >> 8; p[25] = 8 + n;
	memcpy(p + 28, pl, n);
	return tot;
}

/* appends [u16 BE length][packet] to a wfb_tun batch */
static size_t batch_add(uint8_t *b, size_t off, const uint8_t *pkt, size_t n)
{
	b[off] = n >> 8; b[off + 1] = n;
	memcpy(b + off + 2, pkt, n);
	return off + 2 + n;
}

static void test_parse(void)
{
	uint8_t b[256];
	alink_msg_t m;
	size_t n;

	/* alink_gs: f"{ts}:{score}:{score}:{fec_rec}:{lost}:{best_rssi}:{best_snr}:{ants}:{penalty}:{fec_change}" */
	n = framed(b, "1763700000:1470:1470:3:0:-60:20:2:0:0");
	CHECK(alink_parse(b, n, &m) == 0);
	CHECK(m.type == ALINK_MSG_SCORE && m.score == 1470 && m.fec_rec == 3 && m.rssi == -60);
	CHECK(m.snr == 20 && m.ants == 2 && m.idr[0] == '\0');

	n = framed(b, "1763700000:1100:1100:9:4:-80:8:2:0:0:qwer");
	CHECK(alink_parse(b, n, &m) == 0 && m.score == 1100 && !strcmp(m.idr, "qwer"));

	/* PixelPilot: "%ld:%d:%d:%d:%d:%d:%f:0:-1:%d:%s\n", idr_code usually "" */
	n = framed(b, "1763700000:1650:1650:5:1:1650:24.000000:0:-1:2:\n");
	CHECK(alink_parse(b, n, &m) == 0);
	CHECK(m.score == 1650 && m.snr == 24 && m.penalty == -1 && m.fec_change == 2);
	CHECK(m.idr[0] == '\0');                 /* "\n" is not a keyframe request */
	n = framed(b, "1763700000:1650:1650:5:1:1650:24.500000:0:-1:0:abcd\n");
	CHECK(alink_parse(b, n, &m) == 0 && !strcmp(m.idr, "abcd") && m.snr == 25);

	/* no length prefix (a test sender, or a real tunnel later) */
	const char *raw = "1763700000:1900:1900:0:0:-50:30:2:0:0";
	CHECK(alink_parse((const uint8_t *)raw, strlen(raw), &m) == 0 && m.score == 1900);

	n = framed(b, "special:pause_adaptive");
	CHECK(alink_parse(b, n, &m) == 0 && m.type == ALINK_MSG_PAUSE);
	n = framed(b, "special:resume_adaptive");
	CHECK(alink_parse(b, n, &m) == 0 && m.type == ALINK_MSG_RESUME);

	n = framed(b, "hello");
	CHECK(alink_parse(b, n, &m) == -1);
	n = framed(b, "1763700000");
	CHECK(alink_parse(b, n, &m) == -1);     /* no score */
	n = framed(b, "1763700000:abc:abc");
	CHECK(alink_parse(b, n, &m) == -1);
	n = framed(b, "1763700000:1500:1500:0:0:-50:30:2:0:0:toolongcode");
	CHECK(alink_parse(b, n, &m) == 0 && m.idr[0] == '\0');
	CHECK(alink_parse(b, 0, &m) == -1);
}

static void test_tun(void)
{
	uint8_t msg[128], pkt[256], dns[256], batch[1024];
	size_t mn = framed(msg, "1763700000:1470:1470:3:0:-60:20:2:0:0");
	size_t pn = ipv4_udp(pkt, ALINK_PORT, msg, mn, 0);
	size_t dn = ipv4_udp(dns, 53, (const uint8_t *)"xx", 2, 0);
	const uint8_t *pl;
	size_t pll, off = 0, bn;
	alink_msg_t m;

	/* a batch: unrelated packet, ours, ours again */
	bn = batch_add(batch, 0, dns, dn);
	bn = batch_add(batch, bn, pkt, pn);
	bn = batch_add(batch, bn, pkt, pn);
	CHECK(alink_tun_next(batch, bn, &off, ALINK_PORT, &pl, &pll) == 1);
	CHECK(pll == mn && alink_parse(pl, pll, &m) == 0 && m.score == 1470);
	CHECK(alink_tun_next(batch, bn, &off, ALINK_PORT, &pl, &pll) == 1);
	CHECK(alink_tun_next(batch, bn, &off, ALINK_PORT, &pl, &pll) == 0);

	off = 0;                                 /* keepalive: empty datagram */
	CHECK(alink_tun_next(batch, 0, &off, ALINK_PORT, &pl, &pll) == 0);

	off = 0;                                 /* length runs past the batch */
	CHECK(alink_tun_next(batch, pn, &off, ALINK_PORT, &pl, &pll) == -1);

	uint8_t frag[256];                       /* fragments are skipped */
	size_t fn = ipv4_udp(frag, ALINK_PORT, msg, mn, 1);
	off = 0;
	bn = batch_add(batch, 0, frag, fn);
	CHECK(alink_tun_next(batch, bn, &off, ALINK_PORT, &pl, &pll) == 0);

	/* a message sent straight to us is told apart from a batch */
	CHECK(alink_framed(msg, mn));
	bn = batch_add(batch, 0, pkt, pn);
	CHECK(!alink_framed(batch, bn));
	CHECK(!alink_framed(batch, 0));
}

static void test_profiles(const char *shipped)
{
	alink_profile_t p[ALINK_MAX_PROFILES];
	char err[160], warn[256];

	int n = alink_load_profiles(shipped, p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn));
	CHECK(n == 6);
	if (n != 6)
		printf("     %s\n", err);
	CHECK(warn[0] == '\0');                  /* shipped table needs no capping */
	CHECK(p[0].lo == 999 && p[0].mcs == 1 && p[5].hi == 2000 && p[5].mcs == 5);
	for (int i = 0; i < n; i++)              /* fixed FEC: no session restarts */
		CHECK(p[i].fec_k == 8 && p[i].fec_n == 12);
	for (int i = 2; i < n; i++)              /* one MCS and more bitrate each row up */
		CHECK(p[i].mcs == p[i - 1].mcs + 1 && p[i].bitrate > p[i - 1].bitrate);

	/* OpenIPC README example row, unsorted, comments */
	n = alink_parse_profiles(
		"# comment\n"
		"1051 - 2000 long 1 8 12 4000 10 25 0,0,0,0 20 -12  # tail\n"
		"\n"
		"999 - 1050 short 0 8 12 1000 10 25 0,0,0,0 20 -12\n",
		p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn));
	CHECK(n == 2 && p[0].lo == 999 && p[0].short_gi == 1 && p[1].bitrate == 4000);
	CHECK(warn[0] == '\0');

	CHECK(alink_parse_profiles("999 - 2000 long 1 8 12 4000 10 25 0,0,0,0 20\n",
				   p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn)) == -1);
	CHECK(strstr(err, "12 fields") != NULL);
	CHECK(alink_parse_profiles("999 - 1500 long 1 8 12 2000 10 25 0 20 0\n"
				   "1600 - 2000 long 2 8 12 3000 10 25 0 20 0\n",
				   p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn)) == -1);
	CHECK(strstr(err, "gap") != NULL);
	CHECK(alink_parse_profiles("1000 - 2000 long 1 8 12 2000 10 25 0 20 0\n",
				   p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn)) == -1);
	CHECK(alink_parse_profiles("999 - 2000 medium 1 8 12 2000 10 25 0 20 0\n",
				   p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn)) == -1);
	CHECK(alink_parse_profiles("999 - 2000 long 9 8 12 2000 10 25 0 20 0\n",
				   p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn)) == -1);
	CHECK(alink_parse_profiles("999 - 2000 long 1 12 8 2000 10 25 0 20 0\n",
				   p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn)) == -1);
	CHECK(alink_parse_profiles("", p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn)) == -1);

	/* MCS 0 / FEC 8/12 carries ~2166 kbps: 8000 is capped */
	n = alink_parse_profiles("999 - 2000 long 0 8 12 8000 10 25 0 20 0\n",
				 p, ALINK_MAX_PROFILES, err, sizeof(err), warn, sizeof(warn));
	CHECK(n == 1 && p[0].bitrate == alink_capacity_kbps(0, 0, 20, 8, 12) && warn[0]);
	CHECK(alink_capacity_kbps(2, 0, 20, 8, 12) == 6500);
	CHECK(alink_capacity_kbps(2, 0, 40, 8, 12) > 6500);
}

static alink_profile_t table[4];

static void setup(alink_t *a)
{
	char err[160], warn[64];
	alink_parse_profiles(
		"999  - 999   long 0 8 12 1000 30 20 0,0,0,0 20 0\n"
		"1000 - 1300  long 1 8 12 2000 30 20 0,0,0,0 20 0\n"
		"1301 - 1600  long 2 8 12 3500 30 20 0,0,0,0 20 0\n"
		"1601 - 2000  long 3 8 12 5000 30 20 0,0,0,0 20 0\n",
		table, 4, err, sizeof(err), warn, sizeof(warn));
	alink_init(a, table, 4, 1000, 1);
}

static alink_msg_t score(int s, const char *idr)
{
	alink_msg_t m;
	memset(&m, 0, sizeof(m));
	m.type = ALINK_MSG_SCORE;
	m.score = s;
	snprintf(m.idr, sizeof(m.idr), "%s", idr);
	return m;
}

static void test_controller(void)
{
	alink_t a;
	alink_action_t act;
	alink_msg_t m;
	uint64_t t = 10000;

	setup(&a);
	alink_tick(&a, t, &act);
	CHECK(!act.change);                      /* no report yet: static config */
	alink_tick(&a, t + 60000, &act);
	CHECK(!act.change);

	m = score(1900, "");
	alink_on_msg(&a, &m, t, &act);
	CHECK(act.change && act.from == -1 && act.to == 3);   /* first report: at once */

	/* worse: at once, but not twice within ALINK_MIN_CHANGE_MS */
	m = score(1100, "");
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(!act.change);
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(act.change && act.from == 3 && act.to == 1);

	/* better: smoothed (0.1 per report) and held for ALINK_HOLD_UP_MS */
	m = score(1900, "");
	int changed_at = -1;
	for (int i = 1; i <= 80 && changed_at < 0; i++) {
		alink_on_msg(&a, &m, t += 100, &act);
		if (act.change)
			changed_at = i;
	}
	CHECK(changed_at >= 30 && changed_at <= 50);         /* ~1 s smoothing + 3 s hold */
	CHECK(a.cur == 3);

	/* a dip resets the hold */
	m = score(1450, "");
	alink_on_msg(&a, &m, t += 300, &act);
	CHECK(act.change && a.cur == 2);
	m = score(1900, "");
	for (int i = 0; i < 25; i++)
		alink_on_msg(&a, &m, t += 100, &act);
	m = score(1350, "");                     /* still above 1301: target stays 2 */
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(!act.change && a.up_since_ms == 0);

	/* ground goes quiet: fallback after fallback_ms, once */
	uint64_t last = t;
	alink_tick(&a, last + 900, &act);
	CHECK(!act.change);
	alink_tick(&a, last + 1001, &act);
	CHECK(act.change && act.to == act.from - 1 && act.to > 0);   /* one row */
	alink_tick(&a, last + 2000, &act);
	CHECK(!act.change);
	alink_tick(&a, last + 2001, &act);
	CHECK(act.change && act.to == 0 && a.prof[a.cur].lo == 999);
	alink_tick(&a, last + 4000, &act);
	CHECK(!act.change);

	/* reports again: no smoothing from the old value, 1 s hold out of fallback */
	t = last + 5000;
	m = score(1900, "");
	alink_on_msg(&a, &m, t, &act);
	CHECK(!act.change);
	for (int i = 0; i < 9; i++) {
		alink_on_msg(&a, &m, t += 100, &act);
		CHECK(!act.change);
	}
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(act.change && act.to == 3);

	/* keyframe requests: once per code, at most one per second */
	m = score(1900, "abcd");
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(act.keyframe);
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(!act.keyframe);
	m = score(1900, "efgh");
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(!act.keyframe);
	alink_on_msg(&a, &m, t += 1000, &act);
	CHECK(act.keyframe);
	a.keyframe = 0;
	m = score(1900, "ijkl");
	alink_on_msg(&a, &m, t += 2000, &act);
	CHECK(!act.keyframe);

	/* SIGHUP: the encoder is back at the config's bitrate -> apply again */
	alink_reconfigure(&a, table, 4, 1000, 1);
	m = score(1900, "");
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(act.change && act.from == -1 && act.to == 3);

	/* paused: reports still count, no changes, no fallback */
	m.type = ALINK_MSG_PAUSE;
	alink_on_msg(&a, &m, t += 100, &act);
	m = score(1000, "");
	alink_on_msg(&a, &m, t += 300, &act);
	CHECK(!act.change && a.cur == 3);
	alink_tick(&a, t + 5000, &act);
	CHECK(!act.change);
	m.type = ALINK_MSG_RESUME;
	alink_on_msg(&a, &m, t += 100, &act);
	m = score(1000, "");
	alink_on_msg(&a, &m, t += 300, &act);
	CHECK(act.change && act.to == 1);

	/* scores outside 1000..2000 are clamped */
	CHECK(alink_find(&a, 500) == 0 && alink_find(&a, 2500) == 3 && alink_find(&a, 1301) == 2);
}

/* the shipped rows: SNR <12 MCS 1, 12-19 MCS 2, 20-25 MCS 3, 26+ MCS 4 */
static alink_profile_t snr_table[5];

static void setup_snr(alink_t *a)
{
	char err[160], warn[64];
	CHECK(alink_parse_profiles(
		"999  - 999   long 1 8 16 2500 30 20 0,0,0,0 20 0\n"
		"1000 - 1359  long 1 8 16 2500 30 20 0,0,0,0 20 0\n"
		"1360 - 1599  long 2 8 16 3800 30 20 0,0,0,0 20 0\n"
		"1600 - 1779  long 3 8 16 3800 30 20 0,0,0,0 20 0\n"
		"1780 - 2000  long 4 8 16 3800 30 20 0,0,0,0 20 0\n",
		snr_table, 5, err, sizeof(err), warn, sizeof(warn)) == 5);
	alink_init(a, snr_table, 5, 1000, 1);
}

/* like PixelPilot: score from RSSI (here a constant, to show it is ignored) */
static alink_msg_t rep(int snr, int lost, int fec)
{
	alink_msg_t m = score(1900, "");
	m.snr = snr;
	m.lost = lost;
	m.fec_rec = fec;
	return m;
}

/* reports every 100 ms until a change; returns the report count or -1 */
static int until_change(alink_t *a, alink_msg_t m, uint64_t *t, int max, alink_action_t *act)
{
	for (int i = 1; i <= max; i++) {
		alink_on_msg(a, &m, *t += 100, act);
		if (act->change)
			return i;
	}
	return -1;
}

static void test_snr(void)
{
	alink_t a;
	alink_action_t act;
	alink_msg_t m;
	uint64_t t = 10000;

	CHECK(alink_snr_score(12) == 1360 && alink_snr_score(20) == 1600);
	CHECK(alink_snr_score(40) == 2000 && alink_snr_score(-5) == 1000);

	setup_snr(&a);
	CHECK(a.signal == ALINK_SIG_SNR);        /* the default */
	m = rep(16, 0, 0);
	alink_on_msg(&a, &m, t, &act);
	CHECK(act.change && act.to == 2 && !strcmp(act.why, "start"));
	CHECK(a.last_score == 1480);             /* from the SNR, not the sender's 1900 */

	/* SNR 22 is inside the MCS 3 row but not 3 dB into it: stay */
	CHECK(until_change(&a, rep(22, 0, 0), &t, 60, &act) < 0 && a.cur == 2);
	/* SNR 24: 4 dB in, up after the 3 s hold (smoothing starts near 22) */
	int n = until_change(&a, rep(24, 0, 0), &t, 80, &act);
	CHECK(n >= 30 && n <= 45 && act.to == 3 && !strcmp(act.why, "snr"));

	/* one short hole, counted in ten reports: no reason to step down */
	m = rep(24, 15, 0);
	for (int i = 0; i < 10; i++) {
		alink_on_msg(&a, &m, t += 100, &act);
		CHECK(!act.change);
	}
	/* the next one long after: again none */
	CHECK(until_change(&a, rep(24, 0, 0), &t, 110, &act) < 0 && a.cur == 3);
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(!act.change && a.loss_steps == 0);
	CHECK(until_change(&a, rep(24, 0, 0), &t, 110, &act) < 0 && a.cur == 3);

	/* many lost packets: one row down at once, though the SNR is fine */
	m = rep(24, 90, 0);                      /* of 422 per second */
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(act.change && act.to == 2 && !strcmp(act.why, "lost") && a.loss_steps == 1);
	/* the same 1 s count again in the next reports: one event, not more steps */
	m = rep(24, 3, 0);
	for (int i = 0; i < 14; i++) {
		alink_on_msg(&a, &m, t += 100, &act);
		CHECK(!act.change);
	}
	/* a few in every report and it does not end: already below the SNR's
	 * row, so no further down, and after the bar back up in spite of it
	 * (the Mini sat at MCS 1 for minutes at SNR 18) */
	uint64_t t0 = t, until = a.bar_until_ms[3];
	n = until_change(&a, m, &t, 300, &act);
	CHECK(n > 0 && act.to == 3 && a.loss_steps == 1 && t >= until && t - t0 >= 10000);
	/* there it goes on: down again, barred for longer */
	n = until_change(&a, m, &t, 30, &act);
	CHECK(n >= 10 && act.to == 2 && a.loss_steps == 2 && a.bar_ms[3] == 2 * ALINK_BAR_MS);
	/* a large loss goes further down, but not into the fallback row */
	m = rep(24, 90, 0);
	n = until_change(&a, m, &t, 30, &act);
	CHECK(n >= 14 && n <= 17 && act.to == 1 && a.loss_steps == 3);
	for (int i = 0; i < 20; i++) {
		alink_on_msg(&a, &m, t += 100, &act);
		CHECK(!act.change);
	}
	CHECK(a.cur == 1);

	/* clean again with a strong signal: the rows that failed stay barred,
	 * then the 3 s hold */
	n = until_change(&a, rep(30, 0, 0), &t, 400, &act);
	CHECK(n > 0 && act.to == 2 && t >= a.bar_until_ms[2] + ALINK_HOLD_UP_MS);
	CHECK(t <= a.bar_until_ms[2] + ALINK_HOLD_UP_MS + 1000);
	n = until_change(&a, rep(30, 0, 0), &t, 400, &act);
	CHECK(n > 0 && act.to == 4 && t >= a.bar_until_ms[3]);

	/* SNR falls: down at once, straight to its row */
	m = rep(10, 0, 0);
	alink_on_msg(&a, &m, t += 300, &act);
	CHECK(act.change && act.to == 1 && !strcmp(act.why, "snr"));

	/* many FEC repairs hold it down for longer; few do not */
	n = until_change(&a, rep(30, 0, ALINK_FEC_HOLD + 1), &t, 200, &act);
	CHECK(n >= 100 && n <= 120 && act.to == 4);
	m = rep(10, 0, 0);
	alink_on_msg(&a, &m, t += 4000, &act);
	CHECK(act.to == 1);
	n = until_change(&a, rep(30, 0, ALINK_FEC_HOLD), &t, 100, &act);
	CHECK(n >= 30 && n <= 50 && act.to == 4);

	/* the top row fails, comes back after the bar, fails again: the bar
	 * doubles, up to the limit; the rows below stay in use */
	uint32_t want = ALINK_BAR_MS;
	for (int i = 0; i < 6; i++) {
		m = rep(30, 90, 0);
		alink_on_msg(&a, &m, t += 2000, &act);
		CHECK(act.change && act.to == 3 && a.bar_ms[4] == want);
		t0 = t;
		n = until_change(&a, rep(30, 0, 0), &t, 1000, &act);
		CHECK(n > 0 && act.to == 4 && t - t0 >= want);
		want = want * 2 > ALINK_BAR_MAX_MS ? ALINK_BAR_MAX_MS : want * 2;
	}
	/* clean for long: a failure counts as the first again */
	until_change(&a, rep(30, 0, 0), &t, 1000, &act);
	m = rep(30, 90, 0);
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(act.change && act.to == 3 && a.bar_ms[4] == ALINK_BAR_MS);

	/* as measured at SNR 20: 3 to 9 packets lost every second and a half
	 * (counted per report). Stays, and may still go up. */
	setup_snr(&a);
	m = rep(20, 0, 0);
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(a.cur == 3);
	for (int i = 0; i < 600; i++) {
		m = rep(i < 300 ? 20 : 30, i % 15 == 5 ? (i % 4 ? 3 : 9) : 0, 0);
		alink_on_msg(&a, &m, t += 100, &act);
		CHECK(a.loss_steps == 0);
	}
	CHECK(a.cur == 4);
	/* 5 %, in holes: down within three seconds */
	n = -1;
	for (int i = 0; i < 40 && n < 0; i++) {
		m = rep(30, i % 10 == 0 ? 22 : 0, 0);
		alink_on_msg(&a, &m, t += 100, &act);
		if (act.change)
			n = i;
	}
	CHECK(n >= 10 && n <= 30 && act.to == 3 && !strcmp(act.why, "lost"));
	/* a weak uplink, a report every 800 ms, a small hole in each: these are
	 * not losses without end */
	setup_snr(&a);
	m = rep(24, 0, 0);
	alink_on_msg(&a, &m, t += 100, &act);
	m = rep(24, 5, 0);
	for (int i = 0; i < 20; i++) {
		alink_on_msg(&a, &m, t += 800, &act);
		CHECK(!act.change);
	}
	/* no reports: one row, then the fallback, each with a keyframe */
	setup_snr(&a);
	m = rep(20, 0, 0);
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(a.cur == 3);
	alink_tick(&a, t + 1100, &act);
	CHECK(act.change && act.to == 2 && act.keyframe);
	alink_tick(&a, t + 2100, &act);
	CHECK(act.change && act.to == 0 && act.keyframe);
	/* reports again: back to the row it had in a second, no 3 dB margin */
	t += 3000;
	n = until_change(&a, m, &t, 50, &act);
	CHECK(n >= 10 && n <= 12 && act.to == 3);
	/* the same after the first step only, also with some repairs */
	alink_tick(&a, t += 1100, &act);
	CHECK(act.change && act.to == 2);
	n = until_change(&a, rep(20, 0, ALINK_FEC_HOLD + 5), &t, 50, &act);
	CHECK(n >= 10 && n <= 12 && act.to == 3);
	/* weaker than before: stays where the signal says */
	alink_tick(&a, t += 1100, &act);
	CHECK(act.change && act.to == 2);
	CHECK(until_change(&a, rep(17, 0, 0), &t, 50, &act) < 0 && a.cur == 2);
	/* a long gap seen at once: straight to the fallback */
	alink_tick(&a, t += 2500, &act);
	CHECK(act.change && act.to == 0 && act.keyframe);
	/* at the slowest MCS already: no keyframe, and no first step */
	setup_snr(&a);
	m = rep(8, 0, 0);
	alink_on_msg(&a, &m, t += 100, &act);
	alink_tick(&a, t + 1100, &act);
	CHECK(!act.change);
	alink_tick(&a, t += 2100, &act);
	CHECK(act.change && act.to == 0 && !act.keyframe);
	/* the share is of what is really sent: half the bitrate, half the limit */
	setup_snr(&a);
	a.max_kbps = 1900;
	m = rep(24, 0, 0);
	alink_on_msg(&a, &m, t += 100, &act);
	m = rep(24, 45, 0);
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(act.change && act.to == 2);

	/* no SNR in the report (0 / empty): the sender's score is used */
	m = rep(0, 0, 0);
	m.score = 1100;
	alink_on_msg(&a, &m, t += 300, &act);
	CHECK(act.change && act.to == 1 && !strcmp(act.why, "score"));

	/* alink_signal = score: the SNR is ignored */
	setup_snr(&a);
	a.signal = ALINK_SIG_SCORE;
	m = rep(5, 0, 0);                        /* score 1900, SNR 5 */
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(act.change && act.to == 4);

	/* parsed from PixelPilot's line: SNR, lost, fec_rec land in the fields */
	CHECK(alink_parse((const uint8_t *)"1763700000:1650:1650:7:2:1650:18.600000:0:-1:0:\n",
			  strlen("1763700000:1650:1650:7:2:1650:18.600000:0:-1:0:\n"), &m) == 0);
	CHECK(m.snr == 19 && m.lost == 2 && m.fec_rec == 7);
}

/* alink_gs 26.8: counts per 100 ms, each on its own */
static void test_interval_counts(void)
{
	alink_t a;
	alink_action_t act;
	alink_msg_t m;
	uint64_t t = 10000;
	int n = 0;

	setup_snr(&a);
	/* repairs now and then, as on a good link: recognised by that */
	for (int i = 0; i < 40; i++) {
		m = rep(24, 0, i % 7 == 3 ? 2 : 0);
		alink_on_msg(&a, &m, t += 100, &act);
	}
	CHECK(a.short_counts >= 2 && a.cur == 3);
	/* a hole of 15 packets: shown for a second, no reason to step */
	m = rep(24, 15, 0);
	alink_on_msg(&a, &m, t += 100, &act);
	CHECK(!act.change && a.last_lost == 15);
	CHECK(until_change(&a, rep(24, 0, 0), &t, 9, &act) < 0 && a.last_lost == 15);
	CHECK(until_change(&a, rep(24, 0, 0), &t, 60, &act) < 0 && a.last_lost == 0 && a.loss_steps == 0);
	/* every fourth packet gone: 10 per report, one row down in under a second
	 * (limit 84 of 422 a second) */
	m = rep(24, 12, 0);
	n = until_change(&a, m, &t, 20, &act);
	CHECK(n >= 5 && n <= 8 && act.to == 2 && !strcmp(act.why, "lost"));
	/* 1 packet in every other report: 5 a second, 1 %: stays */
	setup_snr(&a);
	a.short_counts = 5;
	for (int i = 0; i < 200; i++) {
		m = rep(24, i & 1, 0);
		alink_on_msg(&a, &m, t += 100, &act);
	}
	CHECK(a.loss_steps == 0 && a.cur == 3);
	/* 4 %: 3.4 in every other report, down within three seconds */
	n = -1;
	for (int i = 0; i < 40 && n < 0; i++) {
		m = rep(24, i & 1 ? 4 : 0, 0);
		alink_on_msg(&a, &m, t += 100, &act);
		if (act.change)
			n = i;
	}
	CHECK(n >= 10 && n <= 30 && act.to == 2);

	/* counts over the last second: one loss shows in ten reports and is not
	 * summed up again, whatever the repairs do */
	setup_snr(&a);
	for (int i = 0; i < 300; i++) {
		m = rep(24, i % 40 < 10 ? 15 : 0, i % 25 < 12 ? 3 : 0);
		alink_on_msg(&a, &m, t += 100, &act);
		CHECK(a.last_lost == m.lost);
	}
	CHECK(a.short_counts == 0 && a.loss_steps == 0);
	/* the same with reports missing */
	for (int i = 0; i < 300; i++) {
		if (i % 3 == 1)
			continue;
		m = rep(24, i % 40 < 10 ? 15 : 0, 0);
		alink_on_msg(&a, &m, t = 1000000 + i * 100, &act);
	}
	CHECK(a.short_counts == 0);
}

int main(int argc, char **argv)
{
	test_parse();
	test_tun();
	test_profiles(argc > 1 ? argv[1] : "files/txprofiles.conf");
	test_controller();
	test_snr();
	test_interval_counts();
	printf("alink: %d/%d ok\n", total - fails, total);
	return fails != 0;
}
