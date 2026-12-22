/*
 * The DVR's control loop, shared by rkfpv (Luckfox) and rkcam (ZERO 3W):
 * everything around a dvr_t that does not depend on the chip.
 *
 *   - commands: SIGUSR1 starts recording, SIGUSR2 stops it (fpv dvr start /
 *     stop); state in /tmp/dvr.status, rewritten every second and at once
 *     when a new file opens (bblog reads its name);
 *   - arm / disarm of the flight controller: bblog's SIGRTMIN / SIGRTMIN+1
 *     and its status file (/tmp/bblog.status), or the OSD telemetry's armed
 *     flag (dvr_trigger = arm without the blackbox);
 *   - dvr_trigger = arm: record from arm to dvr_arm_tail s after disarm;
 *   - live settings on SIGHUP (dvr_segment, dvr_min_free, ...).
 *
 * The backend makes the dvr_t (its writer, its stream), pushes the frames
 * and asks for an IDR when dvr_want_idr() says so. It calls:
 *   dvr_run_signal()  from its signal handler (SIGUSR1/2, SIGRTMIN, +1)
 *   dvr_run_begin()   once the dvr_t exists (or with NULL and the reason)
 *   dvr_run_poll()    every loop turn (cheap)
 *   dvr_run_reload()  on SIGHUP with the new settings
 *   dvr_run_end()     before dvr_destroy()
 */
#ifndef DVR_RUN_H
#define DVR_RUN_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "dvr.h"
#include "osd_run.h"

#define DVR_STATUS "/tmp/dvr.status"
#define BBLOG_STATUS "/tmp/bblog.status"

typedef struct {
	dvr_t *dvr;
	const char *off;                /* state when dvr is NULL: disabled, no-card, ... */
	int trigger, arm_tail, blackbox, idle;
	int armed;                      /* the FC, as far as we know */
	uint64_t stop_at;               /* dvr_trigger = arm: stop then, after disarm */
	int bb_arms_seen, bb_disarms_seen;
	int bbst, bb_in_log_polls, bb_idle_polls, arm_polls;
	uint64_t t_arm_poll, tel_armed_since, t_status;
	unsigned opened;
} dvr_run_t;

/* from a signal handler; 1 if the signal was the DVR's */
int dvr_run_signal(int sig);

/* dir is a mount point of its own (an unmounted /mnt/dvr is a plain
 * directory on the root filesystem, which recording would fill) */
int dvr_run_is_mountpoint(const char *dir);

/* where to record, from the settings: 1 = go ahead; 0 = not, *off says why
 * ("disabled", "no-card"). dvr_need_mount = 0 (a board that records into a
 * directory of its root filesystem) only needs the directory. */
int dvr_run_wanted(const rkfpv_config_t *c, const char **off);

/* a dvr_t for a stream of this size; NULL when out of memory */
dvr_t *dvr_run_make(const rkfpv_config_t *c, const dvr_writer *w, int width, int height,
		    int fps, int kbps);

/* dvr may be NULL (off = why); starts recording as the settings say */
void dvr_run_begin(dvr_run_t *r, const rkfpv_config_t *c, dvr_t *dvr, const char *off);

/* arm / disarm, commands, status file. orun: the OSD loop's telemetry, NULL
 * if there is none. */
void dvr_run_poll(dvr_run_t *r, const osd_run_t *orun, uint64_t now_us);

/* SIGHUP: the live DVR settings */
void dvr_run_reload(dvr_run_t *r, const rkfpv_config_t *n, int telem_open);

/* "REC", "CARD FULL" or "" for the OSD */
void dvr_run_rec_label(dvr_run_t *r, char *buf, size_t n);

/* the status line (state=... file=...) for the stats */
void dvr_run_state(dvr_run_t *r, char *buf, size_t n);

/* before dvr_destroy(): the status file says off */
void dvr_run_end(dvr_run_t *r);

#endif
