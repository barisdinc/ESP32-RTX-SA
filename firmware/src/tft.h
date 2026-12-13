/*
 * ILI9341 320x240 (PANEL_TFT 1) or ILI9488 480x320 (PANEL_TFT 2) TFT over SPI (GP-SPI2, write only, 18-bit colour), drawn without a frame buffer: the screen is a set of slots,
 * each a box of scaled text (or a plain box), and tft_poll() sends the slots that changed, a few pixels a call.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#if PANEL_TFT == 2
#define TFT_W 480
#define TFT_H 320
#else
#define TFT_W 320
#define TFT_H 240
#endif
#define TFT_SLOTS 32
#define TFT_TEXT 12 /* characters a slot at most */

#define TFT_UNDERLINE 1u /* a line under the text in its colour (the box has room for it: 7 * sy + 6 rows) */
#define TFT_INVERT 2u    /* the whole text in swapped colours */
#define TFT_NARROW 4u    /* cells three columns wide: glyph columns 1 .. 3 (a point and its gap) */
#define TFT_NONE 0xFFu   /* inv: no character in swapped colours */

/* Colours as 0xRRGGBB (the panel shows 6 bits of each). */
#define TFT_BLACK 0x000000u
#define TFT_WHITE 0xFFFFFFu

/* Pins: data, clock, data/command, reset, chip select. Blocking: about 300 ms. */
void tft_init(unsigned mosi, unsigned sck, unsigned dc, unsigned rst, unsigned cs);

/* Slot `id` as text: `len` character cells (s padded with spaces) of 6 x 7 columns and rows (a NARROW cell 3 x 7), scaled sx and
 * sy times, at x, y; character `inv` (or none: TFT_NONE) in swapped colours. Only a change is drawn again. */
void tft_text(unsigned id, unsigned x, unsigned y, unsigned len, const char *s, unsigned sx, unsigned sy, uint32_t fg, uint32_t bg,
              unsigned flags, unsigned inv);

/* Blocking, before the receiver starts (it uses the ROM's flash routines): the picture at `address` in the flash, as
 * tools/splash.py makes it, over the whole screen. False, and nothing drawn, if there is none of the screen's size there. */
bool tft_picture(uint32_t address);

#if PANEL_TFT == 1
/*
 * The ILI9341 screen is made of pictures in the flash (tools/ui/uigen.c makes them, `make flash` writes them): slots of four
 * kinds, each a box that tft_poll() sends again when it changed, reading the flash through SPI1 as it goes (no frame buffer, no
 * ROM). id: 0 .. TFT_SLOTS - 1; a slot set again with the same values is not sent again.
 */
#define TFT_CELLS 8      /* characters of a cells slot at most */
#define TFT_ALL 0xFEu    /* inv: every character in the other font */
#define UI_BG_OFFSET 8u  /* the background in ui.bin: 320 x 240 after its header */

struct tft_font { /* a font of cells: one picture per character, side by side in ui.bin */
    uint32_t at;
    uint16_t h, bg; /* height; the colour around the text (RGB565) */
    const char *chars;
    const uint8_t *w;
};
struct tft_pic {
    uint32_t at;
    uint16_t x, y, w, h;
};

/* Blocking, before the receiver starts: where ui.bin is in the flash, the hash its header must have, its fonts; false if it is not
 * there (or not the one this image was built with). */
bool tft_ui(uint32_t address, uint32_t hash, const struct tft_font *fonts);
/* A picture of ui.bin at offset `at` (stride: its width) in the box; cover: the slots it overlaps are drawn again after it. */
void tft_img(unsigned id, unsigned x, unsigned y, unsigned w, unsigned h, uint32_t at, unsigned stride, bool cover);
void tft_fill(unsigned id, unsigned x, unsigned y, unsigned w, unsigned h, uint16_t rgb565, bool cover);
/* Text of cells in a box w wide (its height the font's), aligned 0 left, 1 centred, 2 right; character inv (or TFT_ALL, or
 * TFT_NONE) in font alt. */
#define TFT_UP 3u /* align: a column of turned cells (uigen.c: up_cells), read upwards, centred in w (its length) */
void tft_cells(unsigned id, unsigned x, unsigned y, unsigned w, unsigned font, unsigned alt, unsigned inv, unsigned align,
               const char *s);
/* The meter's needle at pos (0 .. 4096: the scale), drawn over the background. */
void tft_needle(unsigned id, unsigned pos);
void tft_hide(unsigned id);
/*
 * The waterfall and the spectrum, at the right edge: columns x .. x + w - 1 scroll from right to left (the panel's vertical
 * scrolling, which runs across the landscape screen), TFT_SPEC_W columns right of them show the spectrum, its bars growing from
 * the waterfall's side. tft_scroll_area() once, blocking, before the receiver starts; then tft_spectrum() with each line of TFT_H
 * levels (0 .. 255, the first at the top): the spectrum, the line as the waterfall's newest column, the scroll. The line must
 * stay as it is until tft_idle(id).
 */
#define TFT_SPEC_W 32
void tft_scroll_area(unsigned x, unsigned w);
void tft_spectrum(unsigned id, const uint8_t *line);
bool tft_idle(unsigned id); /* slot id is drawn: not waiting, not being sent */
/* Waits until no flash read is out: before the ROM's flash routines (settings_save). */
void tft_flash_release(void);
#else
/* Fills the whole screen with `color` before anything else, and hides every slot until it is set again (a new screen). */
void tft_clear(uint32_t color);

#endif

/* Sends up to 21 pixels (63 bytes) of what changed, if the bus is free; false when nothing is left to send. */
bool tft_poll(void);
