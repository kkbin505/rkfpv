/* OSD drawing, shared by every board (see osd.h). The canvas comes from a
 * backend: osd_rgn.c (Luckfox), osd_mpp.c (ZERO 3W). */
#include "osd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "osd_font.h"

struct osd {
	int w, h;                       /* canvas size */
	int bpp;                        /* 2 or 8 */
	const osd_font_t *font;
	const osd_backend_t *be;
	void *ctx;
	uint8_t *buf;                   /* valid between osd_begin and osd_commit */
	int stride;                     /* bytes per row */
	int drawing;
	unsigned long errors;           /* backend calls failed: logged 1st, 2nd, 4th, 8th ... */
};

/* a backend error repeats at every redraw (4/s): log it with doubling gaps */
static int osd_log_err(osd_t *o)
{
	o->errors++;
	return (o->errors & (o->errors - 1)) == 0;
}

osd_t *osd_new(int w, int h, int bpp, const osd_backend_t *be, void *ctx)
{
	if ((bpp != 2 && bpp != 8) || w <= 0 || h <= 0)
		return NULL;
	osd_t *o = calloc(1, sizeof *o);
	if (!o)
		return NULL;
	o->w = w;
	o->h = h;
	o->bpp = bpp;
	o->font = h >= 1000 ? &osd_font_large : &osd_font_small;
	o->be = be;
	o->ctx = ctx;
	fprintf(stderr, "osd: %dx%d %dbpp overlay on %s (font %dx%d)\n",
		w, h, bpp, be->name, o->font->w, o->font->h);
	return o;
}

void osd_destroy(osd_t *o)
{
	if (!o)
		return;
	if (o->be->destroy)
		o->be->destroy(o->ctx);
	free(o);
}

void *osd_backend_ctx(const osd_t *o) { return o->ctx; }

int osd_width(const osd_t *o) { return o->w; }
int osd_height(const osd_t *o) { return o->h; }
int osd_line_height(const osd_t *o) { return o->font->h; }
int osd_char_width(const osd_t *o) { return o->font->w; }

int osd_begin(osd_t *o)
{
	uint8_t *buf = NULL;
	int stride = 0;
	if (o->be->begin(o->ctx, &buf, &stride) || !buf || stride <= 0) {
		if (osd_log_err(o))
			fprintf(stderr, "osd: %s: no canvas (%lu errors)\n", o->be->name, o->errors);
		return -1;
	}
	o->buf = buf;
	o->stride = stride;
	/* the other canvas still holds an older picture: start empty */
	memset(buf, 0, (size_t)stride * o->h);
	o->drawing = 1;
	return 0;
}

int osd_commit(osd_t *o)
{
	if (!o->drawing)
		return -1;
	o->drawing = 0;
	if (o->be->commit(o->ctx)) {
		if (osd_log_err(o))
			fprintf(stderr, "osd: %s: commit failed (%lu errors)\n", o->be->name, o->errors);
		return -1;
	}
	return 0;
}

/* 2 bits per pixel: the leftmost pixel in the HIGHEST bits (seen on the
 * board: lowest-first mirrored every 4 pixels, "NO FC DATA" became noise).
 * 8 bits per pixel: one byte each. */
#define PX_SHIFT(x) ((3 - ((x) & 3)) * 2)

static inline unsigned get(const osd_t *o, int x, int y)
{
	const uint8_t *row = o->buf + (size_t)y * o->stride;
	return o->bpp == 8 ? row[x] : (row[x / 4] >> PX_SHIFT(x)) & 3u;
}

static inline void put(osd_t *o, int x, int y, unsigned v)
{
	if (x < 0 || y < 0 || x >= o->w || y >= o->h)
		return;
	uint8_t *row = o->buf + (size_t)y * o->stride;
	if (o->bpp == 8) {
		row[x] = (uint8_t)v;
		return;
	}
	uint8_t *p = row + x / 4;
	int sh = PX_SHIFT(x);
	*p = (uint8_t)((*p & ~(3u << sh)) | (v << sh));
}

void osd_text(osd_t *o, int x, int y, const char *s)
{
	if (!o->drawing)
		return;
	const osd_font_t *f = o->font;
	for (; *s; s++, x += f->w - 2) {        /* cells overlap by the outline */
		int c = (unsigned char)*s;
		if (c < f->first || c > f->last)
			c = '?';
		const uint8_t *g = f->data + (size_t)(c - f->first) * f->w * f->h;
		for (int gy = 0; gy < f->h; gy++)
			for (int gx = 0; gx < f->w; gx++) {
				uint8_t v = g[gy * f->w + gx];
				if (v == 3)
					put(o, x + gx, y + gy, 3);
				else if (v == 2) {
					/* outline must not cut into the neighbour's glyph */
					int px = x + gx, py = y + gy;
					if (px >= 0 && py >= 0 && px < o->w && py < o->h &&
					    get(o, px, py) != 3)
						put(o, px, py, 2);
				}
			}
	}
}

void osd_text_right(osd_t *o, int right_x, int y, const char *s)
{
	int n = (int)strlen(s);
	osd_text(o, right_x - n * (o->font->w - 2) - 2, y, s);
}

/* black edge pixel that never covers white (crossing lines, corners) */
static inline void put_edge(osd_t *o, int x, int y)
{
	if (x < 0 || y < 0 || x >= o->w || y >= o->h)
		return;
	if (get(o, x, y) != 3)
		put(o, x, y, 2);
}

void osd_box(osd_t *o, int x, int y, int w, int h)
{
	if (!o->drawing || w < 8 || h < 8)
		return;
	/* clip to the canvas first: a huge box costs no more than a full one */
	int x1 = x + w - 1, y1 = y + h - 1;
	int cx0 = x < 0 ? 0 : x, cy0 = y < 0 ? 0 : y;
	int cx1 = x1 >= o->w ? o->w - 1 : x1, cy1 = y1 >= o->h ? o->h - 1 : y1;
	if (cx0 > cx1 || cy0 > cy1)
		return;
	/* white core (layers 1-2), then the black edges (layers 0 and 3) */
	for (int pass = 0; pass < 2; pass++)
		for (int l = 0; l < 4; l++) {
			int white = l == 1 || l == 2;
			if (white != (pass == 0))
				continue;
			for (int i = cx0; i <= cx1; i++) {
				if (i < x + l || i > x1 - l)
					continue;
				if (white) { put(o, i, y + l, 3); put(o, i, y1 - l, 3); }
				else { put_edge(o, i, y + l); put_edge(o, i, y1 - l); }
			}
			for (int j = cy0; j <= cy1; j++) {
				if (j < y + l || j > y1 - l)
					continue;
				if (white) { put(o, x + l, j, 3); put(o, x1 - l, j, 3); }
				else { put_edge(o, x + l, j); put_edge(o, x1 - l, j); }
			}
		}
}

void osd_cross(osd_t *o, int cx, int cy, int size)
{
	if (!o->drawing)
		return;
	for (int d = -size; d <= size; d++) {
		if (d > -4 && d < 4)
			continue;               /* gap in the middle */
		for (int t = -2; t <= 2; t++) {
			unsigned v = (t == -2 || t == 2) ? 2 : 3;   /* black edge, white core */
			put(o, cx + d, cy + t, v);
			put(o, cx + t, cy + d, v);
		}
	}
}
