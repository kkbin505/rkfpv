/* OSD on the Luckfox boards: rockit region overlay (see osd_rgn.c) */
#ifndef RKFPV_OSD_RGN_H
#define RKFPV_OSD_RGN_H

#include "osd.h"

/* handle: RGN handle (unique per region); venc_chn: encoder to attach to */
osd_t *osd_create(int handle, int venc_chn, int width, int height);

#endif
