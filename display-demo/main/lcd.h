/* ILI9341 320x240 on SPI2 with DMA, 16-bit colour (RGB565, bytes in the panel's order). */
#pragma once

#include <stdint.h>

#define LCD_W 320
#define LCD_H 240

void lcd_init(void);
/* Sends rows y0 .. y1 - 1 of a full-screen buffer (LCD_W pixels a row); returns when they are out. */
void lcd_rows(const uint16_t *fb, int y0, int y1);
/* Sends the rectangle x0 .. x1 - 1, y0 .. y1 - 1 of a full-screen buffer. */
void lcd_rect(const uint16_t *fb, int x0, int y0, int x1, int y1);
