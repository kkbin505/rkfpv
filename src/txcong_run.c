#include "txcong_run.h"

#include <stdio.h>
#include <string.h>

/* -1 = no adapter */
static long long tx_dropped(const char *path)
{
	char dev[32] = "", p[96];
	long long v = -1;
	FILE *f;

	if (!path) {
		if (!(f = fopen(TXCONG_DEV_FILE, "re")))
			return -1;
		if (fscanf(f, "%31s", dev) != 1 || strchr(dev, '/'))
			dev[0] = '\0';
		fclose(f);
		if (!dev[0])
			return -1;
		snprintf(p, sizeof(p), "/sys/class/net/%s/statistics/tx_dropped", dev);
		path = p;
	}
	if (!(f = fopen(path, "re")))
		return -1;
	if (fscanf(f, "%lld", &v) != 1)
		v = -1;
	fclose(f);
	return v;
}

int txcong_run_poll(txcong_run_t *r, int target, uint64_t now)
{
	if (now < r->next_ms)
		return 0;
	r->next_ms = now + TXCONG_PERIOD_MS;
	int was = r->g.cap;
	unsigned long cuts = r->g.cuts;
	if (!txcong_step(&r->g, tx_dropped(r->path), target, now))
		return 0;
	/* log the way down and the end, not every step up */
	if (r->g.cuts != cuts)
		fprintf(stderr, "tx_backoff: the radio cannot send it all (%lu packets dropped): %d kbps\n",
			r->g.drops - r->logged, txcong_limit(&r->g, target));
	else if (was && !r->g.cap)
		fprintf(stderr, "tx_backoff: the radio keeps up again: %d kbps\n", target);
	r->logged = r->g.drops;
	return txcong_limit(&r->g, target);
}

void txcong_run_reset(txcong_run_t *r)
{
	txcong_reset(&r->g);
}

void txcong_run_stats(const txcong_run_t *r, int target)
{
	if (r->g.cap)
		fprintf(stderr, "tx_backoff: at %d of %d kbps, %lu packets dropped by the radio so far\n",
			r->g.cap, target, r->g.drops);
}
