/*
 * OSD burned into the encoded video. The drawing is shared by every board;
 * a backend gives it a canvas the encoder hardware blends into every frame,
 * so drawing costs CPU only when the content changes:
 *   osd_rgn.c  Luckfox (rockit region, 2 bits per pixel)
 *   osd_mpp.c  ZERO 3W (MPP encoder OSD, 8-bit palette index per pixel)
 *
 * Pixel values, the same for every backend: 0 transparent, 2 black (outline),
 * 3 white (glyph). A 2bpp canvas holds them as they are; an 8bpp backend maps
 * them with its palette.
 *
 * One full-frame canvas per encoder. Use: osd_begin() -> draw (osd_text,
 * osd_cross, ...) -> osd_commit().
 */
#ifndef RKFPV_OSD_H
#define RKFPV_OSD_H

#include <stdint.h>

typedef struct osd osd_t;

/* What a board provides. begin: a canvas to draw into (another one than the
 * encoder reads) and its row length in bytes; commit: show it. 0 = ok. */
typedef struct {
	const char *name;
	int (*begin)(void *ctx, uint8_t **buf, int *stride);
	int (*commit)(void *ctx);
	void (*destroy)(void *ctx);
} osd_backend_t;

/* w, h: canvas size as the backend made it; bpp: 2 or 8 */
osd_t *osd_new(int w, int h, int bpp, const osd_backend_t *be, void *ctx);
void osd_destroy(osd_t *o);
void *osd_backend_ctx(const osd_t *o);

int osd_begin(osd_t *o);                /* get a cleared canvas; 0 = ok */
void osd_text(osd_t *o, int x, int y, const char *s);   /* top-left pixel */
void osd_text_right(osd_t *o, int right_x, int y, const char *s);
void osd_cross(osd_t *o, int cx, int cy, int size);
/* outline rectangle, top-left x y, outer size w x h: 2 px white between
 * 1 px black edges, like the font */
void osd_box(osd_t *o, int x, int y, int w, int h);
int osd_commit(osd_t *o);               /* show what was drawn; 0 = ok */

int osd_width(const osd_t *o);
int osd_height(const osd_t *o);
int osd_line_height(const osd_t *o);
int osd_char_width(const osd_t *o);

#endif
