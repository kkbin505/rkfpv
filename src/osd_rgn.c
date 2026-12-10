/* OSD backend for the Luckfox boards: the SDK's region (RGN) overlay. The
 * VENC hardware blends a 2-bit-per-pixel canvas into every frame; rockit
 * double-buffers it (draw into one while the encoder reads the other).
 * The drawing itself is osd.c, shared with the other boards. */
#include "osd_rgn.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rk_comm_rgn.h"
#include "rk_mpi_rgn.h"

#define WHITE 0xFFFFFF
#define BLACK 0x000000

typedef struct {
	RGN_HANDLE handle;
	MPP_CHN_S chn;
	RGN_CANVAS_INFO_S canvas;
} rgn_t;

static int rgn_begin(void *ctx, uint8_t **buf, int *stride)
{
	rgn_t *g = ctx;
	RK_S32 r = RK_MPI_RGN_GetCanvasInfo(g->handle, &g->canvas);
	if (r != RK_SUCCESS || !g->canvas.u64VirAddr)
		return -1;
	*buf = (uint8_t *)(uintptr_t)g->canvas.u64VirAddr;
	*stride = (int)g->canvas.u32VirWidth / 4;       /* 2 bits per pixel */
	return 0;
}

static int rgn_commit(void *ctx)
{
	rgn_t *g = ctx;
	return RK_MPI_RGN_UpdateCanvas(g->handle) == RK_SUCCESS ? 0 : -1;
}

static void rgn_destroy(void *ctx)
{
	rgn_t *g = ctx;
	RK_MPI_RGN_DetachFromChn(g->handle, &g->chn);
	RK_MPI_RGN_Destroy(g->handle);
	free(g);
}

static const osd_backend_t rgn_backend = { "rockit RGN", rgn_begin, rgn_commit, rgn_destroy };

osd_t *osd_create(int handle, int venc_chn, int width, int height)
{
	rgn_t *g = calloc(1, sizeof *g);
	if (!g)
		return NULL;
	int w = width & ~15, h = height & ~15;  /* region size and position: 16-aligned */
	g->handle = handle;
	g->chn.enModId = RK_ID_VENC;
	g->chn.s32DevId = 0;
	g->chn.s32ChnId = venc_chn;

	RGN_ATTR_S a;
	memset(&a, 0, sizeof a);
	a.enType = OVERLAY_RGN;
	a.unAttr.stOverlay.enPixelFmt = RK_FMT_2BPP;
	a.unAttr.stOverlay.u32CanvasNum = 2;    /* draw into one while the encoder reads the other */
	a.unAttr.stOverlay.stSize.u32Width = w;
	a.unAttr.stOverlay.stSize.u32Height = h;
	RK_S32 r = RK_MPI_RGN_Create(handle, &a);
	if (r != RK_SUCCESS) {
		fprintf(stderr, "osd: RGN_Create(%d, %dx%d): %#x\n", handle, w, h, r);
		free(g);
		return NULL;
	}

	RGN_CHN_ATTR_S c;
	memset(&c, 0, sizeof c);
	c.bShow = RK_TRUE;
	c.enType = OVERLAY_RGN;
	c.unChnAttr.stOverlayChn.stPoint.s32X = 0;
	c.unChnAttr.stOverlayChn.stPoint.s32Y = 0;
	c.unChnAttr.stOverlayChn.u32BgAlpha = 0;
	c.unChnAttr.stOverlayChn.u32FgAlpha = 255;
	c.unChnAttr.stOverlayChn.u32Layer = (RK_U32)handle & 7;
	/* 2bpp pixel: bit 1 = opaque, bit 0 = LUT index. So 0 = transparent,
	 * 2 = LUT[0] (outline), 3 = LUT[1] (glyph). Seen on the board: with the
	 * two swapped, every stroke showed as a white outline around black. */
	c.unChnAttr.stOverlayChn.u32ColorLUT[0] = BLACK;
	c.unChnAttr.stOverlayChn.u32ColorLUT[1] = WHITE;
	r = RK_MPI_RGN_AttachToChn(handle, &g->chn, &c);
	if (r != RK_SUCCESS) {
		fprintf(stderr, "osd: RGN_AttachToChn(%d -> venc %d): %#x\n", handle, venc_chn, r);
		RK_MPI_RGN_Destroy(handle);
		free(g);
		return NULL;
	}
	osd_t *o = osd_new(w, h, 2, &rgn_backend, g);
	if (!o)
		rgn_destroy(g);
	return o;
}
