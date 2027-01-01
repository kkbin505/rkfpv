/* alink_run.c against a fake wfb_tx: profile applied, a restarted wfb_tx
 * brought back, no bitrate raise while the radio does not answer. */
#include "alink_run.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static int bad, n;
#define CHECK(c) do { n++; if (!(c)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static struct { volatile int run, mcs, k, n, ldpc, sets, extra; int s, port; } tx = { .run = 1, .mcs = 2, .k = 8, .n = 12, .ldpc = 1 };

static void *fake_tx(void *arg)
{
	uint8_t b[64], o[16];
	struct sockaddr_in f;
	(void)arg;
	for (;;) {
		socklen_t l = sizeof(f);
		ssize_t r = recvfrom(tx.s, b, sizeof(b), 0, (struct sockaddr *)&f, &l);
		if (r < 0) return NULL;
		if (r < 5 || !tx.run) { if (r == 1) return NULL; continue; }
		size_t ol = 8;
		memset(o, 0, sizeof(o));
		memcpy(o, b, 4);
		switch (b[4]) {
		case 1: tx.k = b[5]; tx.n = b[6]; tx.sets++; break;
		case 2:
			if (r != 12 + tx.extra || (tx.extra && b[12] != 9)) { o[7] = 22; break; }    /* EINVAL, as wfb_tx */
			tx.ldpc = b[6]; tx.mcs = b[9]; tx.sets++; break;
		case 3: o[8] = tx.k; o[9] = tx.n; ol = 10; break;
		case 4: o[9] = tx.ldpc; o[11] = 20; o[12] = tx.mcs; o[15] = 9; ol = 15 + tx.extra; break;
		}
		sendto(tx.s, o, ol, 0, (struct sockaddr *)&f, l);
	}
}

static int kbps, idrs;
static int set_kbps(void *c, int k) { (void)c; kbps = k; return 0; }
static int idr_mcs, idr_kbps, idr_fb;
static void idr(void *c, int fb) { (void)c; idrs++; idr_mcs = tx.mcs; idr_kbps = kbps; idr_fb = fb; }

static int udp(int port, int *got)
{
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t l = sizeof(a);
	if (bind(s, (struct sockaddr *)&a, sizeof(a)) || getsockname(s, (struct sockaddr *)&a, &l)) return -1;
	*got = ntohs(a.sin_port);
	return s;
}

static char osd[24];
static const char *shown(const alink_run_t *r, const rkfpv_config_t *c, uint64_t t)
{
	alink_run_osd(r, c, t, osd, sizeof(osd));
	if (strlen(osd) > (size_t)osd_elem_chars[OSD_ALINK]) printf("too long: %s\n", osd), bad++;
	return osd;
}
#define SHOWS(s) do { n++; if (strcmp(shown(&r, &c, t), s)) { bad++; printf("FAIL line %d: OSD '%s', not '%s'\n", __LINE__, osd, s); } } while (0)

static int out;
static struct sockaddr_in to;
static void report(int snr, int lost, const char *code)
{
	char m[100];
	snprintf(m, sizeof(m), "1:1500:1500:0:%d:-60:%d:1:0:0:%s\n", lost, snr, code);
	sendto(out, m, strlen(m), 0, (struct sockaddr *)&to, sizeof(to));
}

static void drops(const char *path, long n)
{
	FILE *f = fopen(path, "w");
	fprintf(f, "%ld\n", n);
	fclose(f);
}

/* a radio that carries `room` kbit/s and drops the rest, for `s` seconds;
 * returns the dropped packets of the last half, *avg = kbit/s there */
static long radio(txcong_t *g, long long *cnt, uint64_t *t, int room, int s, int *avg)
{
	long late = 0, sum = 0;
	for (int i = 0; i < s * 10; i++) {
		int k = txcong_limit(g, 5000);
		long d = k > room ? (k - room) / 100 + 1 : 0;
		*cnt += d;
		txcong_step(g, *cnt, 5000, *t += 100);
		if (i >= s * 5) { late += d; sum += k; }
	}
	*avg = (int)(sum / (s * 5));
	return late;
}

static void congestion(void)
{
	txcong_t g;
	long long cnt = 12345;
	uint64_t t = 50000;
	int avg;

	memset(&g, 0, sizeof(g));
	CHECK(radio(&g, &cnt, &t, 9000, 10, &avg) == 0 && g.cuts == 0 && avg == 5000);
	/* room for 3500 of 5000: settles close under it, tries less and less */
	long d = radio(&g, &cnt, &t, 3500, 120, &avg);
	CHECK(avg > 2700 && avg <= 3500 && d < 60 && g.hold_ms > TXCONG_HOLD_MS);
	/* free again: all the way back */
	radio(&g, &cnt, &t, 9000, 90, &avg);
	CHECK(g.cap == 0 && avg == 5000);
	/* no room at all: stops at the floor */
	radio(&g, &cnt, &t, 100, 20, &avg);
	CHECK(g.cap == TXCONG_FLOOR_KBPS);
	/* one or two drops alone change nothing */
	t += 2000;
	txcong_reset(&g);
	CHECK(!txcong_step(&g, cnt += 2, 5000, t += 100) && !g.cap && txcong_recent(&g, t + 100, 200));
	/* adapter unplugged, new one counts from 0 or from more: no cut */
	unsigned long cuts = g.cuts;
	CHECK(!txcong_step(&g, -1, 5000, t += 100) && !txcong_step(&g, 99999999, 5000, t += 100));
	CHECK(!txcong_step(&g, 0, 5000, t += 100) && g.cuts == cuts);
}

/* the test's own table: the shipped ones may change */
static const char TABLE[] =
	"999  - 999   long 1 8 16 2500 30 20 0,0,0,0 20 0\n"
	"1000 - 1359  long 1 8 16 2500 30 20 0,0,0,0 20 0\n"
	"1360 - 1599  long 2 8 16 3800 30 20 0,0,0,0 20 0\n"
	"1600 - 1779  long 3 8 16 3800 30 20 0,0,0,0 20 0\n"
	"1780 - 2000  long 4 8 16 3800 30 20 0,0,0,0 20 0\n";

/* test_alink_run [shipped table ...]: these must load without a warning */
int main(int argc, char **argv)
{
	rkfpv_config_t c, c2;
	alink_run_t r;
	pthread_t th;
	int p;

	config_defaults(&c);
	tx.s = udp(0, &tx.port);
	close(udp(0, &p));
	c.alink_port = p;
	c.wfb_cmd_port = tx.port;
	c.bitrate_kbps = 5000;
	char table[64];
	snprintf(table, sizeof(table), "/tmp/test_alink_table.%d", (int)getpid());
	FILE *tf = fopen(table, "w");
	if (!tf || fputs(TABLE, tf) < 0 || fclose(tf))
		return 2;
	snprintf(c.alink_profiles, sizeof(c.alink_profiles), "%s", table);
	pthread_create(&th, NULL, fake_tx, NULL);
	out = socket(AF_INET, SOCK_DGRAM, 0);
	to = (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons(p), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };

	CHECK(alink_run_open(&r, &c, (alink_ops_t){ set_kbps, idr, NULL }) == 0);
	tx.extra = argc > 2;                    /* a wfb-ng with subch: one byte more */
	char flag[64];
	snprintf(flag, sizeof(flag), "/tmp/test_alink_run.%d", (int)getpid());
	close(creat(flag, 0600));
	r.flag = flag;
	uint64_t t = 1000;
	char cnt[64];
	snprintf(cnt, sizeof(cnt), "/tmp/test_alink_cnt.%d", (int)getpid());
	r.drop_path = cnt;
	drops(cnt, 700);                        /* what it counted before we came */
	alink_run_poll(&r, &c, t);
	CHECK(tx.sets == 0);                    /* no report yet: the config's settings */
	SHOWS("ALINK NO GS");
	report(22, 0, "");
	alink_run_poll(&r, &c, t += 10);
	CHECK(tx.mcs == 3 && tx.k == 8 && tx.n == 16 && tx.ldpc == 1 && kbps == 3800);
	SHOWS("MCS3 3.8M 8/16");

	/* wfb_tx restarted with wfb.yaml's values */
	tx.mcs = 5; tx.n = 12;
	for (int i = 0; i < 11; i++) { report(22, 0, ""); alink_run_poll(&r, &c, t += 100); }
	CHECK(tx.mcs == 3 && tx.n == 16);
	int s0 = tx.sets;
	for (int i = 0; i < 30; i++) { report(22, 0, ""); alink_run_poll(&r, &c, t += 100); }
	CHECK(tx.sets == s0);                   /* nothing to correct, nothing sent */

	report(22, 0, "ab1c");
	alink_run_poll(&r, &c, t += 100);
	CHECK(idrs == 1);

	/* reports stop: fallback, bitrate down */
	alink_run_poll(&r, &c, t += 1500);
	CHECK(tx.mcs == 1 && kbps == 2500);
	CHECK(idrs == 2 && idr_fb && idr_mcs == 1 && idr_kbps == 2500);  /* after the switch */
	SHOWS("MCS1 2.5M NO GS");
	alink_run_poll(&r, &c, t += 1500);
	CHECK(idrs == 2);                       /* once */
	/* back, but wfb_tx does not answer: the bitrate must not go up */
	tx.run = 0;
	for (int i = 0; i < 20; i++) { report(30, 0, ""); alink_run_poll(&r, &c, t += 100); }
	CHECK(r.a.prof[r.a.cur].mcs == 4 && tx.mcs == 1 && kbps == 2500 && r.cmd_err);
	SHOWS("MCS-- 2.5M 8/16");
	tx.run = 1;
	usleep(50000);
	for (int i = 0; i < 11; i++) { report(30, 0, ""); alink_run_poll(&r, &c, t += 100); }
	CHECK(tx.mcs == 4 && kbps == 3800 && !r.cmd_err);

	/* the radio drops packets: bitrate down, and the loss the ground reports
	 * for it does not slow the MCS */
	drops(cnt, 740);
	report(30, 80, "");
	alink_run_poll(&r, &c, t += 100);
	CHECK(kbps == 3040 && tx.mcs == 4);
	SHOWS("MCS4 3.0M TX FULL");
	for (int i = 0; i < 60; i++) { report(30, 0, ""); alink_run_poll(&r, &c, t += 100); }
	CHECK(kbps == 3800 && tx.mcs == 4 && !r.cong.cap);

	/* lost packets on the way: one row down */
	report(30, 80, "");
	alink_run_poll(&r, &c, t += 1500 - 600);
	CHECK(tx.mcs == 3);

	/* reload: a lower limit, applied at the next report */
	c2 = c;
	c2.alink_max_bitrate = 3000;
	alink_run_reload(&r, &c, &c2);
	report(30, 0, "");
	alink_run_poll(&r, &c, t += 100);
	CHECK(kbps == 3000);

	/* switched off (wfb.sh removes the file, starts wfb_tx with its own
	 * values): config's bitrate, no fallback, wfb_tx left alone */
	unlink(flag);
	tx.mcs = 5; tx.n = 12;
	s0 = tx.sets;
	alink_run_poll(&r, &c, t += 1500);      /* reports lost at the same moment: no fallback */
	for (int i = 0; i < 40; i++) alink_run_poll(&r, &c, t += 100);
	CHECK(kbps == 5000 && tx.mcs == 5 && tx.n == 12 && tx.sets == s0 && r.a.cur < 0);
	SHOWS("");
	/* and on again */
	close(creat(flag, 0600));
	report(22, 0, "");
	alink_run_poll(&r, &c, t += 100);
	CHECK(tx.mcs == 3);
	alink_run_poll(&r, &c, t += 100);
	/* link_control = none: the back-off works all the same */
	unlink(flag);
	alink_run_poll(&r, &c, t += 100);
	CHECK(kbps == 5000);
	drops(cnt, 800);
	alink_run_poll(&r, &c, t += 100);
	CHECK(kbps == 4000);
	SHOWS("TX FULL 4.0M");
	/* and can be switched off */
	c2 = c;
	c2.tx_backoff = 0;
	kbps = 5000;                            /* the reload set the encoder */
	alink_run_reload(&r, &c, &c2);
	drops(cnt, 900);
	alink_run_poll(&r, &c, t += 100);
	CHECK(kbps == 5000);
	unlink(cnt);
	unlink(table);
	alink_run_close(&r);
	congestion();

	/* every board's table loads without a bitrate the MCS cannot carry */
	for (int i = 1; i < argc; i++) {
		alink_profile_t q[ALINK_MAX_PROFILES];
		char e[160], w[512];
		int k = alink_load_profiles(argv[i], q, ALINK_MAX_PROFILES, e, sizeof(e), w, sizeof(w));
		CHECK(k > 0 && !w[0]);
	}
	sendto(out, "x", 1, 0, (struct sockaddr *)&(struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons(tx.port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) }, sizeof(to));
	pthread_join(th, NULL);
	printf("alink_run: %d/%d ok\n", n - bad, n);
	return bad != 0;
}
