/* txcong.c (the decision) and txcong_run.c (the counter file) */
#include "config.h"
#include "txcong_run.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int bad, n;
#define CHECK(c) do { n++; if (!(c)) { bad++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void drops(const char *path, long v)
{
	FILE *f = fopen(path, "w");
	fprintf(f, "%ld\n", v);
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

static void counter(void)
{
	char f[64];
	txcong_run_t r;
	uint64_t t = 1000;
	int k = 0;

	memset(&r, 0, sizeof(r));
	snprintf(f, sizeof(f), "/tmp/test_txcong.%d", (int)getpid());
	r.path = f;
	CHECK(txcong_run_poll(&r, 5000, t) == 0);               /* no adapter yet */
	drops(f, 700);                          /* counted before we came: not ours */
	CHECK(txcong_run_poll(&r, 5000, t += 100) == 0);
	drops(f, 740);
	CHECK(txcong_run_poll(&r, 5000, t += 50) == 0);         /* not every frame */
	CHECK(txcong_run_poll(&r, 5000, t += 50) == 4000);
	for (int i = 0; i < 60; i++) {
		int v = txcong_run_poll(&r, 5000, t += 100);
		CHECK(!v || v > k);
		k = v ? v : k;
	}
	CHECK(k == 5000 && !r.g.cap);
	/* a reload while backed off: from the full bitrate again */
	drops(f, 800);
	CHECK(txcong_run_poll(&r, 5000, t += 100) == 4000);
	txcong_run_reset(&r);
	CHECK(txcong_run_poll(&r, 6000, t += 100) == 0 && !r.g.cap);
	unlink(f);
}

int main(void)
{
	rkfpv_config_t c;
	config_defaults(&c);
	CHECK(c.tx_backoff == 1);
	congestion();
	counter();
	printf("txcong: %d/%d ok\n", n - bad, n);
	return bad != 0;
}
