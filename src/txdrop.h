/*
 * How much of the video the air unit loses before it is on the air, for the
 * OSD ("DROP 2.3%"). There are two places, and with a slow radio either one
 * can be where it happens:
 *   - the WiFi driver throws packets away (tx_dropped of the interface);
 *   - wfb_tx is stuck handing packets to the driver and its UDP socket
 *     overflows (the drops column of /proc/net/udp). tx_dropped hardly
 *     moves then.
 * Packets lost on the way to the ground are not in it: the air unit cannot
 * see those.
 */
#ifndef RKFPV_TXDROP_H
#define RKFPV_TXDROP_H

#include <stddef.h>
#include <stdint.h>

#define TXDROP_PERIOD_MS 1000

typedef struct {
	uint64_t next_ms;
	int primed;
	long long sent, tx, drop, over; /* counters at the last look */
	int permille;                   /* lost in the last period, -1 = unknown */
	const char *stats_dir;          /* tests: instead of the interface's */
} txdrop_t;

void txdrop_init(txdrop_t *t);
/* call often, looks once a second. port: wfb_tx's video port; sent: video
 * packets given to it so far */
void txdrop_poll(txdrop_t *t, int port, uint64_t sent, uint64_t now_ms);
/* "DROP 0%", "DROP 2.3%", "DROP 45%"; "" = unknown (no adapter, no wfb_tx) */
void txdrop_osd(const txdrop_t *t, char *buf, size_t len);

/* share lost in two stages, in 1/1000; a loss never shows as 0 */
int txdrop_permille(long long sent, long long over, long long tx, long long drop);

#endif
