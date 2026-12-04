/*
 * Front panel: SSD1306 / SH1106 display, EC11 rotary encoder with push button and three buttons (K1 K2 K3), as on ESP32-DATV-SA.
 *
 *   browse   encoder or K1 / K2: next / previous field (underlined); K3 or encoder push: edit it (on SEND CQ: send the CW call)
 *   edit     encoder: change the value (inverse video); K1 / K2: cursor right / left on the frequency digits;
 *            K3 or encoder push: confirm, the settings are saved; K2 held, or K2 on a field without a cursor: cancel
 *
 * The frequency follows the encoder at once while it is edited (cancel returns to the old one); the other fields take effect when
 * they are confirmed. Everything is polled once per 25 us tick of the main loop (transmitting) or of the receiver (rx.c) and costs at most about 12 us of it.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PANEL_ENC_A 5
#define PANEL_ENC_B 6
#define PANEL_ENC_SW 7
#define PANEL_K1 15 /* next / cursor right */
#define PANEL_K2 16 /* previous / cursor left / cancel */
#define PANEL_K3 17 /* edit / confirm */
#define PANEL_SDA 8
#define PANEL_SCL 9

enum panel_state { PANEL_RX, PANEL_TX, PANEL_CQ }; /* what the radio is doing, shown top right */

/* panel_tick() results, or-ed */
#define PANEL_TUNE 1u    /* settings.dial_hz changed */
#define PANEL_SAVE 2u    /* settings confirmed: save them when the carrier is off (and the receiver stopped) */
#define PANEL_SEND_CQ 4u /* send the CW call */

void panel_init(bool sh1106); /* after settings_load(): pins and display (true: SH1106, false: SSD1306) */
unsigned panel_tick(uint32_t gpio_in, enum panel_state state);
