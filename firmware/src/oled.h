/* SSD1306 or SH1106 128x64 display on two GPIOs (bit-banged I2C), sent a little at a time so that a 40 kHz loop keeps its timing. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

bool oled_init(unsigned sda_gpio, unsigned scl_gpio, bool sh1106); /* probes 0x3C and 0x3D, blanks the screen (about 60 ms); false: none */
void oled_set_sh1106(bool sh1106);                                 /* picture from column 2 (SH1106) or 0 (SSD1306); sends all again */
bool oled_present(void);
bool oled_poll(unsigned steps); /* sends up to `steps` steps (three a bit), 2 us apart; false when nothing was left to send */

/* Drawing into the frame buffer; what changed is sent by oled_poll(). */
void oled_clear(unsigned page);
void oled_text(unsigned page, unsigned x, const char *s);    /* 5x7 font, 6 pixels a character */
unsigned oled_big(unsigned page, unsigned x, const char *s); /* twice the size over two pages; returns the end x */
/* sx times as wide and sy times as tall from pixel row y (any row; drawn into what is there); sx pixels between characters, a
 * point is one glyph column (sx pixels) wide. Returns the end x, after the gap. */
unsigned oled_scaled(unsigned y, unsigned x, const char *s, unsigned sx, unsigned sy);
/* One column k (0 .. 4) of character c, scaled as oled_scaled() does, at x: for drawing a large text a little at a time. */
void oled_scaled_column(unsigned y, unsigned x, char c, unsigned k, unsigned sx, unsigned sy);
void oled_invert(unsigned page, unsigned x0, unsigned x1);
void oled_line(unsigned page, unsigned x0, unsigned x1, uint8_t bits);
