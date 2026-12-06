/* 5x7 font: five column bytes a character, the top row in bit 0. Space, + - . : 0-9 A-Z _ d k z and 0x7F (a full cell); others show as a space. */
#pragma once

#include <stdint.h>

const uint8_t *font_glyph(char c);
