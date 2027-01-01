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
	const char *alink;               /* adaptive link (alink_run_osd); NULL or "" = not shown */
	const char *txdrop;              /* lost before the air (txdrop_osd), same */
} osd_view_t;

/* one full redraw: begin, draw, commit */
void osd_draw_view(osd_t *o, const osd_view_t *v);

#endif
