#include "txdrop.h"

#include <stdio.h>
#include <string.h>

#include "alink_run.h"  /* ALINK_DEV_FILE */

void txdrop_init(txdrop_t *t)
{
	memset(t, 0, sizeof(*t));
	t->permille = -1;
}

int txdrop_permille(long long sent, long long over, long long tx, long long drop)
{
	if (over > sent)        /* the counters are not read at the same instant */
		over = sent;
	double pass = sent > 0 ? 1.0 - (double)over / sent : 1.0;
	if (tx + drop > 0)
		pass *= (double)tx / (tx + drop);
	int p = (int)((1.0 - pass) * 1000 + 0.5);
	return p == 0 && over + drop > 0 ? 1 : p;
}

static long long counter(const char *dir, const char *name)
{
	char path[128];
	long long v = -1;
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *f = fopen(path, "re");
	if (!f)
		return -1;
	if (fscanf(f, "%lld", &v) != 1)
		v = -1;
	fclose(f);
	return v;
}

/* drops of the UDP sockets bound to port, -1 = nobody listens there */
static long long udp_drops(int port)
{
	char line[256];
	long long sum = -1;
	FILE *f = fopen("/proc/net/udp", "re");
	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f)) {
		unsigned p;
		if (sscanf(line, " %*d: %*8[0-9A-Fa-f]:%x", &p) != 1 || p != (unsigned)port)
			continue;
		line[strcspn(line, "\n")] = '\0';
		size_t n = strlen(line);
		while (n && line[n - 1] == ' ')
			line[--n] = '\0';
		const char *last = strrchr(line, ' ');
		long long d;
		if (last && sscanf(last, "%lld", &d) == 1)
			sum = (sum < 0 ? 0 : sum) + d;
	}
	fclose(f);
	return sum;
}

void txdrop_poll(txdrop_t *t, int port, uint64_t sent, uint64_t now)
{
	char dir[96] = "", dev[32] = "";
	if (now < t->next_ms)
		return;
	t->next_ms = now + TXDROP_PERIOD_MS;
	if (!t->stats_dir) {
		FILE *f = fopen(ALINK_DEV_FILE, "re");
		if (f) {
			if (fscanf(f, "%31s", dev) != 1 || strchr(dev, '/'))
				dev[0] = '\0';
			fclose(f);
		}
		snprintf(dir, sizeof(dir), "/sys/class/net/%s/statistics", dev);
	}
	const char *d = t->stats_dir ? t->stats_dir : dir;
	long long tx = counter(d, "tx_packets"), drop = counter(d, "tx_dropped"), over = udp_drops(port);
	if ((!t->stats_dir && !dev[0]) || tx < 0 || drop < 0 || over < 0) {
		t->primed = 0;
		t->permille = -1;
		return;
	}
	/* a counter that went back: another adapter or a new wfb_tx */
	if (t->primed && tx >= t->tx && drop >= t->drop && over >= t->over)
		t->permille = txdrop_permille((long long)sent - t->sent, over - t->over,
					      tx - t->tx, drop - t->drop);
	t->primed = 1;
	t->sent = (long long)sent;
	t->tx = tx;
	t->drop = drop;
	t->over = over;
}

void txdrop_osd(const txdrop_t *t, char *buf, size_t len)
{
	buf[0] = '\0';
	if (t->permille < 0)
		return;
	if (t->permille == 0 || t->permille >= 100)
		snprintf(buf, len, "DROP %d%%", (t->permille + 5) / 10);
	else
		snprintf(buf, len, "DROP %d.%d%%", t->permille / 10, t->permille % 10);
}
