/* OSD on the ZERO 3W: MPP encoder OSD (see osd_mpp.c) */
#ifndef RKFPV_OSD_MPP_H
#define RKFPV_OSD_MPP_H

#include <rockchip/rk_mpi.h>

#include "osd.h"

/* a full-frame OSD on this encoder (its palette is set here) */
osd_t *osd_mpp_create(MppCtx ctx, MppApi *mpi, int width, int height);
/* the last committed OSD goes with this frame into the encoder; call for
 * every frame before encode_put_frame */
void osd_mpp_attach(osd_t *o, MppFrame frame);

#endif
