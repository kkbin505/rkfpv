/*
 * The bitrate back-off's I/O (txcong.c decides): reads tx_dropped of the
 * interface wfb.sh uses and says which bitrate the encoder should run.
 */
#ifndef RKFPV_TXCONG_RUN_H
#define RKFPV_TXCONG_RUN_H

#include "txcong.h"

#define TXCONG_DEV_FILE "/var/run/wfb_dev"   /* wfb.sh: the interface in use */

typedef struct {
	txcong_t g;
	uint64_t next_ms;
	unsigned long logged;
	const char *path;         /* tests: this file instead of the interface's counter */
} txcong_run_t;

/* Call once per frame. target = the configured bitrate. Returns the bitrate
 * to set now, 0 = no change. */
int txcong_run_poll(txcong_run_t *r, int target, uint64_t now_ms);
/* after a reload: the caller has set the configured bitrate again */
void txcong_run_reset(txcong_run_t *r);
void txcong_run_stats(const txcong_run_t *r, int target);

#endif
