/* OSD backend for the ZERO 3W (RK3566): the MPP encoder's own OSD. The
 * VEPU blends an 8-bit palette-index canvas into every frame while it
 * encodes, so the camera picture stays zero copy. One full-frame region,
 * two buffers (draw into one while the encoder reads the other).
 * The drawing itself is osd.c, shared with the other boards. */
#include "osd_mpp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <rockchip/mpp_buffer.h>
#include <rockchip/mpp_meta.h>
#include <rockchip/rk_venc_cmd.h>

typedef struct {
	MppCtx ctx;
	MppApi *mpi;
	MppBufferGroup grp;
	MppBuffer buf[2];
	int back;                       /* drawn into now */
	int shown;                      /* 0: nothing committed yet */
	MppEncOSDData data;             /* what the encoder blends, per frame */
} mpposd_t;

static int mpp_begin(void *c, uint8_t **buf, int *stride)
{
	mpposd_t *m = c;
	void *p = mpp_buffer_get_ptr(m->buf[m->back]);
	if (!p)
		return -1;
	*buf = p;
	*stride = (int)(m->data.region[0].num_mb_x * 16);
	return 0;
}

static int mpp_commit(void *c)
{
	mpposd_t *m = c;
	/* the encoder reads it by DMA */
	mpp_buffer_sync_end(m->buf[m->back]);
	m->data.buf = m->buf[m->back];
	m->back ^= 1;
	m->shown = 1;
	return 0;
}

static void mpp_destroy_osd(void *c)
{
	mpposd_t *m = c;
	for (int i = 0; i < 2; i++)
		if (m->buf[i])
			mpp_buffer_put(m->buf[i]);
	if (m->grp)
		mpp_buffer_group_put(m->grp);
	free(m);
}

static const osd_backend_t mpp_osd_backend = { "MPP encoder OSD", mpp_begin, mpp_commit, mpp_destroy_osd };

osd_t *osd_mpp_create(MppCtx ctx, MppApi *mpi, int width, int height)
{
	mpposd_t *m = calloc(1, sizeof *m);
	if (!m)
		return NULL;
	m->ctx = ctx;
	m->mpi = mpi;
	int w = width & ~15, h = height & ~15;  /* regions are whole 16x16 macroblocks */
	size_t size = (size_t)w * h;            /* one palette index per pixel */

	/* palette: the pixel values osd.c draws (osd.h) */
	static MppEncOSDPlt plt;
	for (int i = 0; i < 256; i++)
		plt.data[i].val = MPP_ENC_OSD_PLT_TRANS;
	plt.data[2].val = MPP_ENC_OSD_PLT_BLACK;
	plt.data[3].val = MPP_ENC_OSD_PLT_WHITE;
	MppEncOSDPltCfg pc = { MPP_ENC_OSD_PLT_CFG_CHANGE_ALL, MPP_ENC_OSD_PLT_TYPE_USERDEF, &plt };
	if (mpi->control(ctx, MPP_ENC_SET_OSD_PLT_CFG, &pc)) {
		fprintf(stderr, "osd: encoder refused the OSD palette\n");
		goto fail;
	}
	if (mpp_buffer_group_get_internal(&m->grp, MPP_BUFFER_TYPE_DRM) ||
	    mpp_buffer_get(m->grp, &m->buf[0], size) || mpp_buffer_get(m->grp, &m->buf[1], size)) {
		fprintf(stderr, "osd: no %zu byte buffers for the OSD\n", size);
		goto fail;
	}
	m->data.num_region = 1;
	m->data.region[0].enable = 1;
	m->data.region[0].inverse = 0;
	m->data.region[0].start_mb_x = 0;
	m->data.region[0].start_mb_y = 0;
	m->data.region[0].num_mb_x = (RK_U32)w / 16;
	m->data.region[0].num_mb_y = (RK_U32)h / 16;
	m->data.region[0].buf_offset = 0;

	osd_t *o = osd_new(w, h, 8, &mpp_osd_backend, m);
	if (o)
		return o;
fail:
	mpp_destroy_osd(m);
	return NULL;
}

void osd_mpp_attach(osd_t *o, MppFrame frame)
{
	if (!o)
		return;
	mpposd_t *m = osd_backend_ctx(o);
	if (!m->shown)
		return;
	MppMeta meta = mpp_frame_get_meta(frame);
	if (meta)
		mpp_meta_set_ptr(meta, KEY_OSD_DATA, &m->data);
}
