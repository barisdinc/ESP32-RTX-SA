/*
 * uigen: draws the ILI9341 main screen's pictures on the PC and writes them for the firmware.
 *
 *     uigen OUT.bin OUT.h
 *
 * OUT.bin goes into the flash (Makefile: UI_ADDR): a header ("UI01", a hash of the rest), the background of the whole screen and
 * every picture drawn over it (badges, LED digits, text cells), RGB565 with the high byte first, row by row. OUT.h tells the
 * firmware (panel.c) where each one is and where it goes on the screen. The look is the one of the display demo (display-demo/):
 * an analog S meter lit from behind, a sunk panel with the frequency in navy LED digits below it, night colours. The right of the
 * screen is the waterfall and the spectrum, which the firmware draws (tft.c: tft_spectrum()); here only their empty background.
 */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"

#define MW 162 /* meter */
#define MH 106
#define PX 2   /* the panel, under the meter */
#define PY 106
#define PW 158
#define LOW_Y 106 /* the lower left: the panel, or the equaliser screen */
#define DEC_Y 220
#define DEC_H 14
#define WF_X 162 /* the waterfall, then the spectrum (32 columns) to the right edge */
#define SPEC_X 288

#define PANEL_BG 6, 8, 14   /* inside the panel */
#define LOW_BG 8, 9, 13     /* the equaliser screen, over the panel */
#define AMBER 170, 112, 30
#define DARK 18, 12, 0
#define DIM 115, 128, 142
#define TXT 185, 185, 175 /* night: no pure white */

#define PIV_X 81.0f
#define PIV_Y 150.0f
#define ARC_R 108.0f
#define SPAN_DEG 34.0f

static px_t meter_bg[MW * MH];

static void polar(float frac, float r, float *x, float *y)
{
    float a = (frac * 2 - 1) * SPAN_DEG * (float)M_PI / 180;
    *x = PIV_X + r * sinf(a);
    *y = PIV_Y - r * cosf(a);
}

/* Signed distance to a rounded rectangle (negative inside). */
static float rrect_sd(float x, float y, float x0, float y0, float x1, float y1, float r)
{
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f, hx = (x1 - x0) * 0.5f - r, hy = (y1 - y0) * 0.5f - r;
    float qx = fabsf(x - cx) - hx, qy = fabsf(y - cy) - hy;
    float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - r;
}

#define WIN 6 /* the window is this far inside the bezel */

static void meter_background(void)
{
    canvas_t c = {meter_bg, MW, MW, MH};
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float outer = rrect_sd(px, py, 0, 0, MW, MH, 9), win = rrect_sd(px, py, WIN, WIN, MW - WIN, MH - WIN, 6);
            int r, g, b;
            if (win < 0) {
                /* the lamp behind the scale: warm, brightest low in the middle */
                float dx = (x - 81) / 95.0f, dy = (y - 92) / 80.0f, d = sqrtf(dx * dx + dy * dy);
                float k = 1.0f - 0.55f * powf(fminf(d, 1.3f), 1.7f);
                r = (int)(214 * k + 6), g = (int)(178 * k * k + 10), b = (int)(112 * k * k * k + 10); /* a dimmed bulb behind ivory */
                if (r > 255) r = 255;
                /* sunk into the panel: the top and left walls cast a shadow on the scale */
                float st = py - WIN, sl = px - WIN, sb = MH - WIN - py, sr = MW - WIN - px;
                float sh = 0.75f * expf(-st / 4.0f) + 0.5f * expf(-sl / 4.0f) + 0.25f * expf(-sb / 2.5f) + 0.2f * expf(-sr / 2.5f);
                if (sh > 0.85f) sh = 0.85f;
                r = (int)(r * (1 - sh)), g = (int)(g * (1 - sh)), b = (int)(b * (1 - sh));
            } else if (outer < 0) {
                /* the bezel slopes down to the window: dark where it faces away from the light (top, left), bright below */
                float t = py / MH, u = px / MW;
                float k = 34 + 70 * t + 26 * u;
                float depth = fminf(win / (WIN - 1.0f), 1); /* 0 at the window, 1 at the outer edge */
                k = k * (0.75f + 0.25f * depth);
                if (-outer < 1.2f) k = py < MH * 0.5f ? 150 : 40; /* the edge of the panel: lit above, dark below */
                if (win < 1.2f && py > MH * 0.6f) k += 50;        /* light catching the lower lip of the window */
                r = g = (int)k, b = (int)(k * 1.06f);
                if (b > 255) b = 255;
            } else {
                r = g = b = 0;
            }
            float aa_o = fminf(fmaxf(0.5f - outer, 0), 1);
            meter_bg[y * MW + x] = rgb((int)(r * aa_o), (int)(g * aa_o), (int)(b * aa_o));
        }
    (void)c;

    /* the S scale: black arc to S9, red beyond */
    for (float f = 0; f <= 1.0f; f += 0.002f) {
        float x, y;
        polar(f, ARC_R, &x, &y);
        if (f <= 0.6f) gfx_disc(&c, x, y, 1.3f, 12, 8, 4, 255);
        else gfx_disc(&c, x, y, 2.3f, 200, 16, 8, 255);
    }
    for (int s = 1; s <= 9; s++) {
        float f = 0.6f * s / 9, x0, y0, x1, y1;
        int major = s & 1;
        polar(f, ARC_R, &x0, &y0);
        polar(f, ARC_R + (major ? 9 : 5), &x1, &y1);
        gfx_line(&c, x0, y0, x1, y1, major ? 2.4f : 1.6f, 12, 8, 4, 255);
        if (major) {
            char t[4];
            snprintf(t, sizeof(t), "%d", s);
            polar(f, ARC_R + 15, &x0, &y0);
            gfx_text(&c, &font_mid, (int)x0, (int)y0 + 5, t, 10, 6, 2, 1);
            gfx_text(&c, &font_mid, (int)x0 + 1, (int)y0 + 5, t, 10, 6, 2, 1);
        }
    }
    for (int d = 10; d <= 60; d += 10) {
        float f = 0.6f + 0.4f * d / 60, x0, y0, x1, y1;
        int major = d % 20 == 0;
        polar(f, ARC_R, &x0, &y0);
        polar(f, ARC_R + (major ? 9 : 5), &x1, &y1);
        gfx_line(&c, x0, y0, x1, y1, major ? 2.4f : 1.6f, 200, 16, 8, 255);
        if (major) {
            char t[5];
            snprintf(t, sizeof(t), "+%d", d);
            polar(f, ARC_R + 15, &x0, &y0);
            gfx_text(&c, &font_small, (int)x0, (int)y0 + 4, t, 190, 12, 6, 1);
            gfx_text(&c, &font_small, (int)x0 + 1, (int)y0 + 4, t, 190, 12, 6, 1);
        }
    }
    gfx_text(&c, &font_mid, 12, 27, "S", 10, 6, 2, 0);
    gfx_text(&c, &font_mid, 13, 27, "S", 10, 6, 2, 0);
    gfx_text(&c, &font_small, MW - 11, 27, "dB", 190, 12, 6, 2);

    /* PO scale, inside */
    for (float f = 0; f <= 1.0f; f += 0.003f) {
        float x, y;
        polar(f, ARC_R - 26, &x, &y);
        gfx_disc(&c, x, y, 0.9f, 20, 110, 110, 255);
    }
    static const char *po[] = {"0", "25", "50", "100"};
    static const float pof[] = {0, 0.33f, 0.62f, 1.0f};
    for (int i = 0; i < 4; i++) {
        float x0, y0, x1, y1;
        polar(pof[i], ARC_R - 26, &x0, &y0);
        polar(pof[i], ARC_R - 31, &x1, &y1);
        gfx_line(&c, x0, y0, x1, y1, 1.6f, 20, 110, 110, 255);
        polar(pof[i], ARC_R - 38, &x0, &y0);
        gfx_text(&c, &font_tiny, (int)x0, (int)y0 + 4, po[i], 20, 110, 110, 1);
    }
    gfx_text(&c, &font_tiny, 12, 74, "PO", 20, 110, 110, 0);
}



static int LED_R = 40, LED_G = 78, LED_B = 225; /* navy blue LEDs; amber for the digit under the cursor */
static int CORE_R = 120, CORE_G = 150, CORE_B = 255;

/* One digit (or blank), w x h at x, y, slanted; unlit segments glow faintly, as on a real LED display. */
static void seg7(canvas_t *c, float x, float y, float w, float h, char ch)
{
    static const uint8_t map[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F}; /* gfedcba */
    unsigned on = ch >= '0' && ch <= '9' ? map[ch - '0'] : 0;
    float t = w * 0.2f, x0 = t / 2 + 0.5f, x1 = w - t / 2 - 0.5f, y0 = t / 2, ym = h / 2, y1 = h - t / 2, g = t * 0.55f;
    const float seg[7][4] = {
        {x0 + g, y0, x1 - g, y0}, {x1, y0 + g, x1, ym - g}, {x1, ym + g, x1, y1 - g}, {x0 + g, y1, x1 - g, y1},
        {x0, ym + g, x0, y1 - g}, {x0, y0 + g, x0, ym - g}, {x0 + g, ym, x1 - g, ym},
    };
    const float slant = 0.13f;
    for (int pass = 0; pass < 3; pass++)
        for (int i = 0; i < 7; i++) {
            int lit = on >> i & 1;
            if (pass < 2 && !lit) continue;
            if (pass == 2 && lit) {
                float ax = x + seg[i][0] + (h - seg[i][1]) * slant, ay = y + seg[i][1], bx = x + seg[i][2] + (h - seg[i][3]) * slant,
                      by = y + seg[i][3];
                gfx_line(c, ax, ay, bx, by, t * 0.6f, CORE_R, CORE_G, CORE_B, 90); /* a brighter core */
                continue;
            }
            float ax = x + seg[i][0] + (h - seg[i][1]) * slant, ay = y + seg[i][1], bx = x + seg[i][2] + (h - seg[i][3]) * slant,
                  by = y + seg[i][3];
            if (pass == 0) gfx_line(c, ax, ay, bx, by, t + 4, LED_R, LED_G, LED_B, 45);            /* glow */
            else if (lit) gfx_line(c, ax, ay, bx, by, t, LED_R, LED_G, LED_B, 255);
        }
    for (int i = 0; i < 7; i++)
        if (!(on >> i & 1)) {
            float ax = x + seg[i][0] + (h - seg[i][1]) * slant, ay = y + seg[i][1], bx = x + seg[i][2] + (h - seg[i][3]) * slant,
                  by = y + seg[i][3];
            gfx_line(c, ax, ay, bx, by, t, 50, 53, 60, 255);
        }
}


static void badge(canvas_t *c, int x, int y, int w, int h, const char *s, const font_t *f, int br, int bg, int bb, int tr, int tg, int tb)
{
    gfx_round_rect(c, x, y, w, h, 3, br, bg, bb, 255);
    gfx_text(c, f, x + w / 2, y + h - (h - f->ascent + 2) / 2 - 1, s, tr, tg, tb, 1);
}

static void outline(canvas_t *c, int x, int y, int w, int h, const char *s, const font_t *f, int er, int eg, int eb, int tr, int tg, int tb)
{
    gfx_round_rect(c, x, y, w, h, 3, er, eg, eb, 255);
    gfx_round_rect(c, x + 1, y + 1, w - 2, h - 2, 2, 14, 18, 26, 255);
    gfx_text(c, f, x + w / 2, y + h - (h - f->ascent + 2) / 2 - 1, s, tr, tg, tb, 1);
}

/* ---- the background ----------------------------------------------------------------------------------------------- */

static px_t bg[FB_W * FB_H], work[FB_W * FB_H];
static canvas_t screen = {work, FB_W, FB_W, FB_H};

/* The panel: flat inside a frame sunk into the front like the meter's. */
static void panel_background(px_t *fb)
{
    for (int y = 0; y < MH; y++)
        for (int x = PX; x < PX + PW; x++) {
            float px = x + 0.5f, py = y + 0.5f, R = PX + PW;
            float outer = rrect_sd(px, py, PX, 0, R, MH, 8), in = rrect_sd(px, py, PX + 3, 3, R - 3, MH - 3, 5);
            int r = 0, g = 0, b = 0;
            if (in < 0) {
                float sh = 0.6f * expf(-(py - 3) / 3.0f) + 0.4f * expf(-(px - PX - 3) / 3.0f);
                if (sh < 0.02f) sh = 0;
                r = (int)(6 * (1 - sh)), g = (int)(8 * (1 - sh)), b = (int)(14 * (1 - sh));
            } else if (outer < 0) {
                float t = py / MH, v = 30 + 60 * t;
                if (-outer < 1.2f) v = py < MH * 0.5f ? 120 : 34;
                if (in < 1.2f && py > MH * 0.6f) v += 36;
                r = g = (int)v, b = (int)(v * 1.06f);
            }
            fb[(PY + y) * FB_W + x] = rgb(r, g, b);
        }
}

/* The LED window's frame and glass, without digits. */
#define LED_X (PX + 6)
#define LED_Y (PY + 39)
#define LED_W 147
#define LED_H 34
#define LED_CELL 21                            /* a digit and the gap after it (where its point goes) */
#define LED_CELLS 5                            /* kHz and 10 Hz: "277.00" */
#define LED_CX (LED_X + LED_W - 6 - LED_CELLS * LED_CELL)
#define LED_CY (LED_Y + 1)
#define LED_CH (LED_H - 2)
#define GLASS 34, 36, 40
#define MHZ_H 13 /* the MHz, turned, left of the digits: a column MHZ_H wide */
#define MHZ_X (LED_X + 1 + (LED_CX - 3 - LED_X - 1 - MHZ_H) / 2)

static void led_window(canvas_t *c)
{
    gfx_round_rect(c, LED_X, LED_Y, LED_W, LED_H, 4, 66, 70, 78, 255);
    gfx_round_rect(c, LED_X + 1, LED_Y + 1, LED_W - 2, LED_H - 2, 3, GLASS, 255);
    for (int j = 0; j < 5; j++) /* set into the panel: a shadow under its top edge (not over the MHz: its cells are flat) */
        gfx_fill_alpha(c, LED_CX - 2, LED_Y + 2 + j, LED_X + LED_W - 2 - (LED_CX - 2), 1, 0, 0, 0, 120 - 24 * j);
    gfx_fill(c, LED_CX - 3, LED_Y + 4, 1, LED_H - 8, rgb(56, 60, 68)); /* between the MHz and the kHz */
}

static void lower_background(canvas_t *c)
{
    /* CW decoder line: idle */
    gfx_fill(c, 0, DEC_Y, MW, DEC_H, rgb(6, 8, 11));
    gfx_fill(c, 0, DEC_Y, MW, 1, rgb(30, 34, 40));
    badge(c, 2, DEC_Y + 2, 24, 11, "DEC", &font_tiny, 26, 28, 32, 70, 74, 80);
    gfx_text(c, &font_tiny, 32, DEC_Y + 11, "-", 62, 66, 74, 0);
    /* the waterfall before its first line, and the spectrum's background (tft.c: SPEC_BG) */
    gfx_fill(c, WF_X, 0, SPEC_X - WF_X, FB_H, rgb(2, 4, 18));
    gfx_fill(c, SPEC_X, 0, FB_W - SPEC_X, FB_H, rgb(8, 8, 8));
}

static void background(void)
{
    canvas_t c = {bg, FB_W, FB_W, FB_H};
    meter_background();
    for (int y = 0; y < MH; y++)
        memcpy(bg + y * FB_W, meter_bg + y * MW, MW * sizeof(px_t));
    /* the needle's hood and the glass, as in meter_draw() of the demo (the firmware draws the needle under the hood) */
    canvas_t in = {bg + WIN * FB_W + WIN, FB_W, MW - 2 * WIN, MH - 2 * WIN};
    gfx_round_rect(&in, 54 - WIN, 88 - WIN, 54, 30, 8, 28, 26, 26, 255);
    gfx_round_rect(&in, 56 - WIN, 89 - WIN, 50, 3, 1, 80, 74, 68, 120);
    gfx_text(&in, &font_tiny, 81 - WIN, 99 - WIN, "SIGNAL", 150, 136, 112, 1);
    panel_background(bg);
    badge(&c, PX + 7, PY + 5, 36, 13, "VFO A", &font_tiny, 22, 38, 58, 120, 155, 190);
    led_window(&c);
    gfx_text(&c, &font_tiny, PX + 92, PY + 84, "EQ", DIM, 0);
    lower_background(&c);
}

/* ---- output ------------------------------------------------------------------------------------------------------- */

static uint8_t *blob;
static size_t blob_n, blob_cap;
static FILE *hdr;
static char table[1 << 16];
static size_t table_n;

static void out(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    vfprintf(hdr, fmt, a);
    va_end(a);
}

static void row(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    table_n += vsnprintf(table + table_n, sizeof(table) - table_n, fmt, a);
    va_end(a);
}

/* Appends a w x h block of p (stride in pixels): returns its offset in the blob. */
static uint32_t put(const px_t *p, int stride, int w, int h)
{
    uint32_t at = (uint32_t)blob_n;
    if (blob_n + (size_t)w * h * 2 > blob_cap) {
        blob_cap = (blob_n + (size_t)w * h * 2) * 2;
        blob = realloc(blob, blob_cap);
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            px_t v = p[y * stride + x]; /* stored as in memory on the panel's side: high byte first */
            memcpy(blob + blob_n, &v, 2);
            blob_n += 2;
        }
    return at;
}

/* A picture: the rectangle x, y, w, h of `work` (drawn over the background). */
static int sprites;
static void sprite(const char *name, int x, int y, int w, int h)
{
    uint32_t at = put(work + y * FB_W + x, FB_W, w, h);
    row("    {0x%06X, %d, %d, %d, %d}, /* %d %s */\n", at, x, y, w, h, sprites, name);
    out("#define UI_%s %d\n", name, sprites++);
}

static void fresh(void) { memcpy(work, bg, sizeof(work)); }

/* ---- pictures ----------------------------------------------------------------------------------------------------- */

static const char *const modes[] = {"CW", "CW-P", "USB", "LSB", "AM", "FM"};

static void pictures(void)
{
    char name[32];
    /* mode: normal and edited */
    for (int e = 0; e < 2; e++)
        for (int m = 0; m < 6; m++) {
            fresh();
            if (e) badge(&screen, PX + 47, PY + 5, 32, 13, modes[m], &font_tiny, 255, 200, 90, DARK);
            else badge(&screen, PX + 47, PY + 5, 32, 13, modes[m], &font_tiny, AMBER, DARK);
            snprintf(name, sizeof(name), "MODE%s_%d", e ? "_EDIT" : "", m);
            sprite(name, PX + 47, PY + 5, 32, 13);
        }
    /* S readout: S0 .. S9, S9+10 .. S9+60 */
    for (int i = 0; i < 16; i++) {
        char t[8];
        if (i < 10) snprintf(t, sizeof(t), "S%d", i);
        else snprintf(t, sizeof(t), "S9+%d", (i - 9) * 10);
        fresh();
        gfx_text(&screen, &font_small, PX + PW - 34, PY + 16, t, TXT, 2);
        snprintf(name, sizeof(name), "S_%d", i);
        sprite(name, PX + 81, PY + 4, 44, 15);
    }
    /* RX, TX */
    fresh();
    badge(&screen, PX + PW - 30, PY + 5, 24, 13, "RX", &font_tiny, 22, 110, 42, 0, 14, 0);
    sprite("RX", PX + PW - 30, PY + 5, 24, 13);
    fresh();
    badge(&screen, PX + PW - 30, PY + 5, 24, 13, "TX", &font_tiny, 190, 30, 24, 255, 225, 210);
    sprite("TX", PX + PW - 30, PY + 5, 24, 13);
    /* QO-100: off, on, each normal and edited */
    for (int e = 0; e < 2; e++)
        for (int on = 0; on < 2; on++) {
            fresh();
            const char *t = on ? "QO-100" : "QO OFF";
            if (e) badge(&screen, PX + 8, PY + 75, 40, 11, t, &font_tiny, 255, 200, 90, DARK);
            else if (on) outline(&screen, PX + 8, PY + 75, 40, 11, t, &font_tiny, AMBER, 230, 170, 80);
            else outline(&screen, PX + 8, PY + 75, 40, 11, t, &font_tiny, 66, 72, 82, 96, 104, 116);
            snprintf(name, sizeof(name), "QO%s_%d", e ? "_EDIT" : "", on);
            sprite(name, PX + 8, PY + 75, 40, 11);
        }
    /* LO: the ADF4351 not locked, locked */
    for (int on = 0; on < 2; on++) {
        fresh();
        if (on) badge(&screen, PX + 120, PY + 75, 28, 11, "LO", &font_tiny, 40, 150, 70, 0, 20, 0);
        else outline(&screen, PX + 120, PY + 75, 28, 11, "LO", &font_tiny, 66, 72, 82, 96, 104, 116);
        snprintf(name, sizeof(name), "LO_%d", on);
        sprite(name, PX + 120, PY + 75, 28, 11);
    }
    /* RIT, XIT: off and on */
    for (int x = 0; x < 2; x++)
        for (int on = 0; on < 2; on++) {
            fresh();
            int bx = x ? PX + 82 : PX + 8;
            if (on) badge(&screen, bx, PY + 89, 22, 13, x ? "XIT" : "RIT", &font_tiny, AMBER, DARK);
            else badge(&screen, bx, PY + 89, 22, 13, x ? "XIT" : "RIT", &font_tiny, 38, 42, 50, 100, 108, 116);
            snprintf(name, sizeof(name), "%s_%d", x ? "XIT" : "RIT", on);
            sprite(name, bx, PY + 89, 22, 13);
        }
    /* the equaliser screen, over the panel: its title and band names on LOW_BG (the firmware draws the bars and levels) */
    static const char *const bands[] = {"LOW", "MID", "HIGH"};
    fresh();
    gfx_fill(&screen, 0, LOW_Y, MW, FB_H - LOW_Y, rgb(LOW_BG));
    gfx_text(&screen, &font_mid, 6, LOW_Y + 18, "TX EQUALISER", 230, 170, 80, 0);
    gfx_text(&screen, &font_tiny, 6, LOW_Y + 32, "3 dB a step", 96, 104, 116, 0);
    for (int b = 0; b < 3; b++)
        gfx_text(&screen, &font_mid, 4, 160 + 30 * b, bands[b], TXT, 0);
    sprite("EQ_BG", 0, LOW_Y, MW, FB_H - LOW_Y);
    /* the LO setup screen, likewise: its title and field names (the firmware draws the values) */
    static const char *const lo_names[] = {"FREQ", "POWER", "REF"};
    fresh();
    gfx_fill(&screen, 0, LOW_Y, MW, FB_H - LOW_Y, rgb(LOW_BG));
    gfx_text(&screen, &font_mid, 6, LOW_Y + 18, "LO SETUP", 230, 170, 80, 0);
    gfx_text(&screen, &font_tiny, 6, LOW_Y + 32, "ADF4351, RF out A", 96, 104, 116, 0);
    for (int b = 0; b < 3; b++)
        gfx_text(&screen, &font_mid, 4, 160 + 30 * b, lo_names[b], TXT, 0);
    sprite("LO_BG", 0, LOW_Y, MW, FB_H - LOW_Y);
}

/* ---- text cells --------------------------------------------------------------------------------------------------- */

/* A font of cells: for each character of `chars`, a cell as wide as its advance and h high with the text on a flat background;
 * the firmware puts them side by side. All variants of one kind share the widths (only colours differ). */
static int fonts;
static void cells(const char *name, const font_t *f, const char *chars, int h, int base, int br, int bgg, int bb, int tr, int tg,
                  int tb)
{
    static px_t cell[64 * 64];
    canvas_t c = {cell, 64, 64, 64};
    uint32_t first = (uint32_t)blob_n;
    char widths[256] = "";
    for (const char *p = chars; *p; p++) {
        char one[2] = {*p, 0};
        int w = f->g[*p - 32].adv;
        gfx_fill(&c, 0, 0, 64, 64, rgb(br, bgg, bb));
        c.w = w;
        c.h = h;
        gfx_text(&c, f, 0, base, one, tr, tg, tb, 0);
        c.w = c.h = 64;
        put(cell, 64, w, h);
        snprintf(widths + strlen(widths), sizeof(widths) - strlen(widths), "%d,", w);
    }
    out("#define UI_F_%s %d\n", name, fonts++);
    row("    {0x%06X, %d, 0x%04X, \"%s\", (const uint8_t[]){%s}}, /* %s */\n", first, h,
        (unsigned)(((rgb(br, bgg, bb) & 0xFF) << 8) | rgb(br, bgg, bb) >> 8), chars, widths, name);
}

/* A font of turned cells, for a column read upwards (tft.c: TFT_UP): each character as cells() would draw it (h high), turned a
 * quarter left, so h wide and as high as its advance. */
static void up_cells(const char *name, const font_t *f, const char *chars, int h, int base, int br, int bgg, int bb, int tr, int tg,
                     int tb)
{
    static px_t cell[64 * 64], turned[64 * 64];
    canvas_t c = {cell, 64, 64, 64};
    uint32_t first = (uint32_t)blob_n;
    char widths[256] = "";
    for (const char *p = chars; *p; p++) {
        char one[2] = {*p, 0};
        int w = f->g[*p - 32].adv;
        gfx_fill(&c, 0, 0, 64, 64, rgb(br, bgg, bb));
        c.w = w;
        c.h = h;
        gfx_text(&c, f, 0, base, one, tr, tg, tb, 0);
        c.w = c.h = 64;
        for (int gy = 0; gy < h; gy++)
            for (int gx = 0; gx < w; gx++)
                turned[(w - 1 - gx) * h + gy] = cell[gy * 64 + gx];
        put(turned, h, h, w);
        snprintf(widths + strlen(widths), sizeof(widths) - strlen(widths), "%d,", w);
    }
    out("#define UI_F_%s %d\n", name, fonts++);
    row("    {0x%06X, %d, 0x%04X, \"%s\", (const uint8_t[]){%s}}, /* %s */\n", first, h,
        (unsigned)(((rgb(br, bgg, bb) & 0xFF) << 8) | rgb(br, bgg, bb) >> 8), chars, widths, name);
}

/* The LED digits: cells of LED_CELL x LED_CH on the window, ' ' unlit, '0' .. '9', and 'a' .. 'j': '0' .. '9' with a point. */
static void led_cells(const char *name, int r, int g, int b, int cr, int cg, int cb)
{
    LED_R = r, LED_G = g, LED_B = b, CORE_R = cr, CORE_G = cg, CORE_B = cb;
    const char *chars = " 0123456789abcdefghij";
    uint32_t first = (uint32_t)blob_n;
    char widths[256] = "";
    float dh = LED_H - 9, dw = dh * 0.54f;
    for (const char *p = chars; *p; p++) {
        fresh();
        canvas_t cell = {work + LED_CY * FB_W + LED_CX, FB_W, LED_CELL, LED_CH};
        char d = *p >= 'a' ? (char)('0' + *p - 'a') : *p;
        seg7(&cell, 1, 3.5f, dw, dh, d);
        if (*p >= 'a') {
            float cx = 1 + dw + (LED_CELL - dw) * 0.45f, cy = 4 + dh - dw * 0.08f;
            gfx_disc(&cell, cx, cy, dw * 0.13f + 2, LED_R, LED_G, LED_B, 45);
            gfx_disc(&cell, cx, cy, dw * 0.13f, LED_R, LED_G, LED_B, 255);
        }
        put(work + LED_CY * FB_W + LED_CX, FB_W, LED_CELL, LED_CH);
        snprintf(widths + strlen(widths), sizeof(widths) - strlen(widths), "%d,", LED_CELL);
    }
    out("#define UI_F_%s %d\n", name, fonts++);
    row("    {0x%06X, %d, 0x0000, \"%s\", (const uint8_t[]){%s}}, /* %s */\n", first, LED_CH, chars, widths, name);
}

static void text_fonts(void)
{
    led_cells("LED", 40, 78, 225, 120, 150, 255);
    led_cells("LED_CUR", 235, 150, 40, 255, 220, 150);
    /* the MHz, turned, in the LED window */
    up_cells("MHZ", &font_small, " 0123456789", MHZ_H, 10, GLASS, 70, 110, 235);
    up_cells("MHZ_CUR", &font_small, " 0123456789", MHZ_H, 10, GLASS, 235, 150, 40);
    /* the fields of the row under the LED window */
    cells("INFO", &font_tiny, " 0123456789WPMXONFVLSAk", 11, 9, PANEL_BG, DIM);
    cells("INFO_EDIT", &font_tiny, " 0123456789WPMXONFVLSAk", 11, 9, 255, 200, 90, DARK);
    /* the offsets (kHz) */
    cells("OFF_ON", &font_small, " 0123456789+-.", 14, 11, PANEL_BG, 205, 180, 100);
    cells("OFF_OFF", &font_small, " 0123456789+-.", 14, 11, PANEL_BG, 92, 100, 108);
    cells("OFF_CUR", &font_small, " 0123456789+-.", 14, 11, 255, 200, 90, DARK);
    /* equaliser levels */
    cells("EQV", &font_mid, " 0123456789", 18, 14, LOW_BG, TXT);
    cells("EQV_EDIT", &font_mid, " 0123456789", 18, 14, 255, 200, 90, DARK);
    /* the LO setup's values */
    cells("LOV", &font_mid, " 0123456789.-+dBmMHz", 18, 14, LOW_BG, TXT);
    cells("LOV_EDIT", &font_mid, " 0123456789.-+dBmMHz", 18, 14, 255, 200, 90, DARK);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: uigen OUT.bin OUT.h\n");
        return 2;
    }
    hdr = fopen(argv[2], "w");
    out("/* Made by tools/ui/uigen.c: where the pictures in ui.bin are and where they go. Include once (panel.c). */\n#pragma once\n\n");
    out("#include <stdint.h>\n\n");
    blob_n = 8; /* the header, filled in below */
    blob_cap = 1 << 20;
    blob = malloc(blob_cap);
    background();
    put(bg, FB_W, FB_W, FB_H);
    out("#define UI_BG 8u /* the background, 320 x 240 */\n");
    row("static const struct tft_pic ui_pics[] = {\n");
    pictures();
    row("};\n\nstatic const struct tft_font ui_fonts[] = {\n");
    text_fonts();
    row("};\n");
    uint32_t hash = 2166136261u;
    for (size_t i = 8; i < blob_n; i++)
        hash = (hash ^ blob[i]) * 16777619u;
    memcpy(blob, "UI01", 4);
    memcpy(blob + 4, &hash, 4);
    out("\n#define UI_HASH 0x%08Xu /* after \"UI01\" at the start of ui.bin */\n#define UI_BYTES %zu\n", hash, blob_n);
    out("#define UI_LED_X %d\n#define UI_LED_Y %d\n#define UI_LED_CELLS %d\n#define UI_LED_CELL %d\n", LED_CX, LED_CY, LED_CELLS, LED_CELL);
    out("#define UI_MHZ_X %d\n#define UI_MHZ_Y %d\n#define UI_MHZ_LEN %d\n", MHZ_X, LED_Y + 1, LED_H - 2);
    out("#define UI_LOW_BG 0x%04Xu\n", (unsigned)(((rgb(LOW_BG) & 0xFF) << 8) | rgb(LOW_BG) >> 8));
    out("#define UI_PX %d\n#define UI_PY %d\n#define UI_LOW_Y %d\n#define UI_WF_X %d\n#define UI_SPEC_X %d\n\n", PX, PY, LOW_Y, WF_X, SPEC_X);
    fputs(table, hdr);
    fclose(hdr);
    FILE *f = fopen(argv[1], "wb");
    fwrite(blob, 1, blob_n, f);
    fclose(f);
    fprintf(stderr, "uigen: %zu bytes, %d pictures, %d fonts\n", blob_n, sprites, fonts);
    return 0;
}
