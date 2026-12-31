/*
 * Bitrate back-off when the radio cannot send everything (air side only, no
 * reports from the ground needed).
 *
 * When a channel is busy or the MCS too slow for the bitrate, the WiFi
 * driver's queue fills and it throws packets away: the interface's
 * tx_dropped counter rises. Those are holes in the video. So: cut the
 * bitrate at once, wait for a clean spell, then feel the way back up in
 * small steps. A step that brings the drops back is undone and the next try
 * waits twice as long.
 *
 * OpenIPC's alink_drone has the same trigger (allow_xtx_reduce_bitrate);
 * it cuts once to a fixed share and goes straight back after a second.
 *
 * No I/O here: the caller feeds the counter and the clock.
 */
#ifndef RKFPV_TXCONG_H
#define RKFPV_TXCONG_H

#include <stdint.h>

#define TXCONG_PERIOD_MS 100      /* how often the counter is read */
#define TXCONG_MIN_DROPS 3        /* no cut for fewer, unless more follow ... */
#define TXCONG_GAP_MS 1000        /* ... before this much clean time */
#define TXCONG_SETTLE_MS 300      /* the encoder follows a cut within this */
#define TXCONG_FLOOR_KBPS 1000
#define TXCONG_STEP_MS 500        /* between two raises of 5 % */
#define TXCONG_PROBE_MS 1500      /* drops this soon after a raise: its fault */
#define TXCONG_HOLD_MS 1000       /* clean time before the first raise ... */
#define TXCONG_HOLD_MAX_MS 30000  /* ... doubled per failed raise, up to this */
#define TXCONG_FORGET_MS 60000    /* clean for this long: start from HOLD_MS */

typedef struct {
	int cap;                  /* kbit/s, 0 = no limit */
	int before;               /* cap before the last raise */
	int primed;
	int few;                  /* drops not acted on yet */
	long long last;           /* counter */
	uint64_t drop_ms;         /* last drop, 0 = none seen */
	uint64_t cut_ms, raise_ms;
	uint64_t hold_ms;
	unsigned long drops, cuts;
} txcong_t;

/* counter: tx_dropped, < 0 = could not be read. target: the bitrate wanted.
 * Returns 1 when cap changed. */
int txcong_step(txcong_t *t, long long counter, int target, uint64_t now_ms);
/* the radio got faster or was restarted: forget the limit, not the counter */
void txcong_reset(txcong_t *t);
/* 1 = the air unit itself dropped packets in the last `ms` */
int txcong_recent(const txcong_t *t, uint64_t now_ms, uint64_t ms);
/* target under the limit */
int txcong_limit(const txcong_t *t, int target);

#endif
