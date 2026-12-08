/* Anti-aliased bitmap fonts (fonts.c, made by gen_fonts.py). */
#pragma once

#include <stdint.h>

typedef struct {
    uint8_t w, h;    /* coverage bitmap size */
    int8_t x, y;     /* its top left, from the pen on the baseline */
    uint8_t adv;     /* pen advance */
    uint32_t off;    /* in bits[] */
} glyph_t;

typedef struct {
    const glyph_t *g; /* ASCII 32 .. 126 */
    const uint8_t *bits;
    uint8_t ascent, descent;
} font_t;

extern const font_t font_mid, font_small, font_tiny;
