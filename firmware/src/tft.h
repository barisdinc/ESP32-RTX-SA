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
#define TFT_SLOTS 24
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

/* Fills the whole screen with `color` before anything else, and hides every slot until it is set again (a new screen). */
void tft_clear(uint32_t color);

/* Sends up to 21 pixels (63 bytes) of what changed, if the bus is free; false when nothing is left to send. */
bool tft_poll(void);
