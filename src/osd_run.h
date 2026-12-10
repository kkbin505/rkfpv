/*
 * The OSD's running part, shared by every board's video program (rkfpv,
 * rkcam): MAVLink telemetry from mavbridge (udp 14560), shapes from other
 * programs (osd_ext_port), when to redraw (4/s, sooner after new shapes),
 * SoC temperature, link frame rate and wfb uplink for the view.
 *
 * Use, in the video loop:
 *   osd_run_open(&r, ...) once
 *   every pass:  osd_run_poll(&r, now)
 *                if (osd_run_due(&r, now)) { osd_run_view(&r, &v, ...);
 *                    osd_run_draw(osd, &v, clock); osd_run_done(&r, now); }
 *   osd_run_close(&r) at the end
 */
#ifndef RKFPV_OSD_RUN_H
#define RKFPV_OSD_RUN_H

#include <stdint.h>

#include "config.h"
#include "osd.h"
#include "osd_ext.h"
#include "osd_layout.h"
#include "telem.h"

#define OSD_TELEM_PORT 14560             /* mavbridge -c copies the FC stream here */
#define OSD_PERIOD_US 250000             /* 4 redraws per second */
#define OSD_EXT_MIN_US 40000             /* new external shapes: redraw at most 25/s */

typedef struct {
	telem_t telem;
	osd_ext_t ext;                   /* ~4 KB: keep osd_run_t off the stack */
	int telem_fd, ext_fd, ext_dirty, ext_ttl_ms;
	uint64_t t_osd, temp_ms, fps_t0;
	unsigned long fps_n0;
	int temp_ok, temp_c, fps_x10;
} osd_run_t;

/* osd_on: an OSD is drawn; telem_needed: telemetry also wanted without
 * one (rkfpv: arm for dvr_trigger). Opens what is needed, logs failures. */
void osd_run_open(osd_run_t *r, int osd_on, int telem_needed, int ext_port, int ext_ttl_ms,
		  uint64_t now_us);
void osd_run_close(osd_run_t *r);

/* reads telemetry and external shapes that arrived */
void osd_run_poll(osd_run_t *r, uint64_t now_us);
/* 1 when the OSD should be redrawn now */
int osd_run_due(osd_run_t *r, uint64_t now_us);
/* the view to draw: rec = "REC", "CARD FULL" or ""; frames = link frames so
 * far (frame rate over the last second); w, h = stream size shown */
void osd_run_view(osd_run_t *r, osd_view_t *v, const char *rec, unsigned long frames,
		  uint64_t now_us, int w, int h, const osd_pos_t *pos);
/* one redraw of o (NULL: nothing), with the uplink read now; returns us */
uint64_t osd_run_draw(osd_t *o, const osd_view_t *v, uint64_t (*clock_us)(void));
void osd_run_done(osd_run_t *r, uint64_t now_us);

#endif
