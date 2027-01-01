/*
 * The adaptive link's I/O, shared by the video programs (rkfpv, rkcam): the
 * ground's reports come in on alink_port, alink.c picks a profile, MCS and
 * FEC go to wfb_tx's command port, the bitrate to the encoder (ops).
 *
 * Next to that, and also without reports or link_control = alink: when the
 * radio cannot send everything (the interface's tx_dropped rises), the
 * bitrate backs off (txcong.c, setting tx_backoff).
 */
#ifndef RKFPV_ALINK_RUN_H
#define RKFPV_ALINK_RUN_H

#include <stddef.h>
#include <stdint.h>

#include "alink.h"
#include "config.h"
#include "txcong.h"

typedef struct {
	int (*set_kbps)(void *ctx, int kbps);   /* 0 = ok; must not force a keyframe */
	void (*idr)(void *ctx, int fallback);   /* fallback: our own, not the ground's */
	void *ctx;
} alink_ops_t;

typedef struct {
	int on;
	int sock;               /* wfb_rx -p 160 -> tunnel batches */
	int cmd;                /* -> wfb_tx -C */
	alink_t a;
	alink_ops_t ops;
	int kbps;               /* bitrate the encoder was given, 0 = config's */
	int target;             /* the one wanted before the back-off, 0 = config's */
	txcong_t cong;
	uint64_t cong_ms;       /* next look at the counter */
	unsigned long cong_logged;
	const char *drop_path;  /* tests: this file instead of the interface's counter */
	uint64_t check_ms;      /* next comparison with what wfb_tx runs */
	int cmd_err;            /* wfb_tx did not take the last command (logged) */
	uint32_t req_id;
	const char *flag;       /* ALINK_FLAG (tests: another path) */
	int flag_seen;
} alink_run_t;

#define ALINK_CHECK_MS 1000
/* packets the air unit dropped are missing on the ground too, which shows in
 * its reports this much later at most (they count the last second) */
#define ALINK_OWN_LOSS_MS 2000
#define ALINK_DEV_FILE "/var/run/wfb_dev"   /* wfb.sh: the interface in use */
/* wfb.sh keeps this file while link_control = alink. When it goes away the
 * adaptive link was switched off: back to the config's settings, not the
 * fallback for lost reports */
#define ALINK_FLAG "/tmp/alink.on"

/* 0 = on, -1 = off (alink_port = 0, or an error, logged); the back-off
 * works either way */
int alink_run_open(alink_run_t *r, const rkfpv_config_t *c, alink_ops_t ops);
/* after SIGHUP: copies n's alink_* keys into c. The caller has just set the
 * encoder to the config's bitrate; the next report applies a profile again */
void alink_run_reload(alink_run_t *r, rkfpv_config_t *c, const rkfpv_config_t *n);
void alink_run_poll(alink_run_t *r, const rkfpv_config_t *c, uint64_t now_ms);
void alink_run_stats(const alink_run_t *r, const rkfpv_config_t *c, uint64_t now_ms);
/* what the link runs now, for the OSD (at most 19 characters):
 *   MCS5 5.0M 8/12       MCS, bitrate, FEC
 *   MCS5 3.2M TX FULL    backed off: the radio cannot send it all
 *   MCS1 2.5M NO GS      fallback, no reports from the ground
 *   MCS-- 5.0M 8/12      wfb_tx did not take the MCS (tried every second)
 *   ALINK NO GS          switched on, no report yet
 *   TX FULL 3.2M         backed off without the adaptive link
 * "" = nothing to show */
void alink_run_osd(const alink_run_t *r, const rkfpv_config_t *c, uint64_t now_ms,
		   char *buf, size_t len);
void alink_run_close(alink_run_t *r);

#endif
