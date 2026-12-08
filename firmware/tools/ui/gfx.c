#include "gfx.h"

#include <math.h>

void gfx_fill(canvas_t *c, int x, int y, int w, int h, px_t color)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > c->w) w = c->w - x;
    if (y + h > c->h) h = c->h - y;
    for (int j = 0; j < h; j++) {
        px_t *p = c->p + (y + j) * c->stride + x;
        for (int i = 0; i < w; i++)
            p[i] = color;
    }
}

void gfx_blend(canvas_t *c, int x, int y, int r, int g, int b, int alpha)
{
    if ((unsigned)x >= (unsigned)c->w || (unsigned)y >= (unsigned)c->h || alpha <= 0)
        return;
    px_t *p = c->p + y * c->stride + x;
    if (alpha >= 255) {
        *p = rgb(r, g, b);
        return;
    }
    int r0, g0, b0;
    unrgb(*p, &r0, &g0, &b0);
    *p = rgb(r0 + ((r - r0) * alpha >> 8), g0 + ((g - g0) * alpha >> 8), b0 + ((b - b0) * alpha >> 8));
}

void gfx_fill_alpha(canvas_t *c, int x, int y, int w, int h, int r, int g, int b, int alpha)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            gfx_blend(c, x + i, y + j, r, g, b, alpha);
}

void gfx_round_rect(canvas_t *c, int x, int y, int w, int h, int rad, int r, int g, int b, int alpha)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            float dx = 0, dy = 0;
            if (i < rad) dx = rad - i - 0.5f;
            else if (i >= w - rad) dx = i - (w - rad) + 0.5f;
            if (j < rad) dy = rad - j - 0.5f;
            else if (j >= h - rad) dy = j - (h - rad) + 0.5f;
            float d = sqrtf(dx * dx + dy * dy) - rad + 0.5f; /* > 0 outside */
            int a = d <= 0 ? alpha : d >= 1 ? 0 : (int)(alpha * (1 - d));
            gfx_blend(c, x + i, y + j, r, g, b, a);
        }
}

void gfx_line(canvas_t *c, float x0, float y0, float x1, float y1, float wd, int r, int g, int b, int alpha)
{
    float minx = fminf(x0, x1) - wd - 1, maxx = fmaxf(x0, x1) + wd + 1, miny = fminf(y0, y1) - wd - 1, maxy = fmaxf(y0, y1) + wd + 1;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx > c->w - 1) maxx = c->w - 1;
    if (maxy > c->h - 1) maxy = c->h - 1;
    float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy, half = wd * 0.5f;
    for (int y = (int)miny; y <= (int)maxy; y++)
        for (int x = (int)minx; x <= (int)maxx; x++) {
            float px = x + 0.5f - x0, py = y + 0.5f - y0;
            float t = len2 > 0 ? (px * dx + py * dy) / len2 : 0;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            float ex = px - t * dx, ey = py - t * dy, d = sqrtf(ex * ex + ey * ey) - half + 0.5f;
            if (d < 1)
                gfx_blend(c, x, y, r, g, b, d <= 0 ? alpha : (int)(alpha * (1 - d)));
        }
}

void gfx_disc(canvas_t *c, float cx, float cy, float rad, int r, int g, int b, int alpha)
{
    for (int y = (int)(cy - rad - 1); y <= (int)(cy + rad + 1); y++)
        for (int x = (int)(cx - rad - 1); x <= (int)(cx + rad + 1); x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d = sqrtf(dx * dx + dy * dy) - rad + 0.5f;
            if (d < 1)
                gfx_blend(c, x, y, r, g, b, d <= 0 ? alpha : (int)(alpha * (1 - d)));
        }
}

int gfx_text_width(const font_t *f, const char *s)
{
    int w = 0;
    for (; *s; s++)
        if (*s >= 32 && *s < 127)
            w += f->g[*s - 32].adv;
    return w;
}

int gfx_text(canvas_t *c, const font_t *f, int x, int y, const char *s, int r, int g, int b, int align)
{
    if (align)
        x -= align == 1 ? gfx_text_width(f, s) / 2 : gfx_text_width(f, s);
    for (; *s; s++) {
        if (*s < 32 || *s >= 127)
            continue;
        const glyph_t *gl = &f->g[*s - 32];
        const uint8_t *a = f->bits + gl->off;
        for (int j = 0; j < gl->h; j++)
            for (int i = 0; i < gl->w; i++)
                if (a[j * gl->w + i])
                    gfx_blend(c, x + gl->x + i, y + gl->y + j, r, g, b, a[j * gl->w + i]);
        x += gl->adv;
    }
    return x;
}
