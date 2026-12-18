/*
 * Front panel: ILI9341 320x240 or ILI9488 480x320 TFT or SSD1306 / SH1106 OLED display, EC11 rotary encoder with push button and three buttons (K1 K2 K3), as on ESP32-DATV-SA.
 *
 *   browse   encoder or K1 / K2: next / previous field (underlined); K3 or encoder push: edit it (on EQ: open the equaliser)
 *   edit     encoder: change the value (inverse video); K1 / K2: cursor right / left on the frequency digits;
 *            K3 or encoder push: confirm, the settings are saved; K2 held, or K2 on a field without a cursor: cancel
 *
 * The frequency follows the encoder at once while it is edited (cancel returns to the old one); the other fields take effect when
 * they are confirmed. Everything is polled once per 25 us tick of the main loop (transmitting) or of the receiver (rx.c) and costs at most about 12 us of it.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PANEL_ENC_A 6 /* as wired on the N3B front panel: A on 6, B on 5 */
#define PANEL_ENC_B 5
#define PANEL_ENC_SW 7
#define PANEL_K1 17 /* next / cursor right */
#define PANEL_K2 15 /* previous / cursor left / cancel (back) */
#define PANEL_K3 16 /* edit / confirm */
#define PANEL_LO_LOCK 2 /* the ADF4351's MUXOUT, its lock detect (main.c): the LO field */

/* The display, chosen at build time: 1 ILI9341 320x240 SPI TFT (make), 2 ILI9488 480x320 SPI TFT (make SCREEN=ili9488),
 * 0 SSD1306 / SH1106 OLED over I2C (make SCREEN=oled). */
#ifndef PANEL_TFT
#define PANEL_TFT 1
#endif
#define PANEL_SDA 8      /* OLED */
#define PANEL_SCL 9
#define PANEL_TFT_MOSI 8 /* TFT: SDI (MOSI), on the OLED's SDA pin */
#define PANEL_TFT_SCK 9  /* SCK, on the OLED's SCL pin */
#define PANEL_TFT_DC 13  /* DC / RS */
#define PANEL_TFT_RST 14 /* RESET */
#define PANEL_TFT_CS 21  /* CS */
#define PANEL_SPLASH_ADDR 0x110000u /* the start-up logo in the flash, after the partitions (Makefile, tools/splash.py) */
#define PANEL_UI_ADDR 0x150000u     /* the ILI9341 screen's pictures (Makefile, tools/ui/uigen.c) */

enum panel_state { PANEL_RX, PANEL_TX }; /* what the radio is doing, shown top right */

/* panel_tick() results, or-ed */
#define PANEL_TUNE 1u    /* settings.dial_hz changed */
#define PANEL_SAVE 2u    /* settings confirmed: save them when the carrier is off (and the receiver stopped) */

void panel_init(bool sh1106); /* after settings_load(): pins and display (OLED: true SH1106, false SSD1306) */
unsigned panel_tick(uint32_t gpio_in, enum panel_state state);
/* The receiver's level (rx_level(); 0 while transmitting), every tick: the S meter of the ILI9341 screen. */
void panel_meter(float level);
