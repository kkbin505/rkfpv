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
	CHECK(n == 4);
	if (n != 4)
		printf("     %s\n", err);
	CHECK(warn[0] == '\0');                  /* shipped table needs no capping */
	CHECK(p[0].lo == 999 && p[0].mcs == 0 && p[3].hi == 2000 && p[3].bitrate == 5000);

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
	CHECK(act.change && act.to == 0 && a.prof[a.cur].lo == 999);
	alink_tick(&a, last + 2000, &act);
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

int main(int argc, char **argv)
{
	test_parse();
	test_tun();
	test_profiles(argc > 1 ? argv[1] : "files/txprofiles.conf");
	test_controller();
	printf("alink: %d/%d ok\n", total - fails, total);
	return fails != 0;
}
