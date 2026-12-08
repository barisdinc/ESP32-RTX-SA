/* Drawing into a 320x240 RGB565 frame buffer (pixels with their bytes swapped, as the panel takes them); plain C, also built on a PC. */
#pragma once

#include <stdint.h>

#include "assets.h"

#define FB_W 320
#define FB_H 240

typedef uint16_t px_t;

static inline px_t rgb(int r, int g, int b)
{
    unsigned v = ((unsigned)(r & 0xF8) << 8) | ((unsigned)(g & 0xFC) << 3) | ((unsigned)b >> 3);
    return (px_t)(((v & 0xFF) << 8) | (v >> 8));
}
static inline void unrgb(px_t p, int *r, int *g, int *b)
{
    unsigned v = ((p & 0xFF) << 8) | (p >> 8);
    *r = (v >> 8) & 0xF8;
    *g = (v >> 3) & 0xFC;
    *b = (v << 3) & 0xF8;
    *r |= *r >> 5;
    *g |= *g >> 6;
    *b |= *b >> 5;
}

typedef struct {
    px_t *p;
    int stride, w, h; /* a buffer, or a window of one */
} canvas_t;

void gfx_fill(canvas_t *c, int x, int y, int w, int h, px_t color);
void gfx_blend(canvas_t *c, int x, int y, int r, int g, int b, int alpha); /* alpha 0 .. 255 */
void gfx_fill_alpha(canvas_t *c, int x, int y, int w, int h, int r, int g, int b, int alpha);
void gfx_round_rect(canvas_t *c, int x, int y, int w, int h, int radius, int r, int g, int b, int alpha);
/* Anti-aliased line of width wd (pixels), float ends. */
void gfx_line(canvas_t *c, float x0, float y0, float x1, float y1, float wd, int r, int g, int b, int alpha);
void gfx_disc(canvas_t *c, float cx, float cy, float rad, int r, int g, int b, int alpha);
/* Text with its baseline at y; returns the pen position after it. align: 0 left, 1 centre, 2 right of x. */
int gfx_text(canvas_t *c, const font_t *f, int x, int y, const char *s, int r, int g, int b, int align);
int gfx_text_width(const font_t *f, const char *s);
