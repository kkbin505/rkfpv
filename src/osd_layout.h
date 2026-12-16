/* What the OSD shows and where (no SDK calls: testable on the PC). */
#ifndef RKFPV_OSD_LAYOUT_H
#define RKFPV_OSD_LAYOUT_H

#include <stdint.h>

#include "config.h"
#include "osd.h"
#include "osd_ext.h"
#include "telem.h"

typedef struct {
	const telem_t *t;
	const char *rec;                /* "REC", "CARD FULL" or "" */
	int ul_ok, ul_rssi, ul_lq;      /* wfb uplink as received by the air unit */
	uint64_t now_ms;
	int temp_ok, temp_c;             /* SoC temperature, degrees C */
	const osd_ext_t *ext;           /* shapes from other programs, or NULL */
	int ext_ttl_ms;
	int vid_w, vid_h;                /* stream size shown; 0 = not shown */
	int fps_x10;                     /* measured link frame rate x10, <0 = not yet */
	const osd_pos_t *pos;            /* element positions (osd_layout); NULL = defaults */
	int link_ok, mcs, fec_k, fec_n;  /* radio settings in use (wfb.sh: /tmp/wfb_link.status) */
	int tx_dbm_x2;                   /* TX power, half dBm; <0 = unknown */
	int tx_approx;                   /* 1: estimated (8812AU power index), shown with ~ */
} osd_view_t;

/* the link element's text, e.g. "MCS1 8/16 20dBm" ("" without a link) */
void osd_link_text(const osd_view_t *v, char *s, int size);

/* the gforce element's text: the FC's acceleration per body axis, in g,
 * e.g. "X-0.2 Y+0.1 Z+1.3" (Betaflight: X forward, Y left, Z up) */
void osd_gforce_text(const telem_t *t, char *s, int size);

/* one full redraw: begin, draw, commit */
void osd_draw_view(osd_t *o, const osd_view_t *v);

#endif
