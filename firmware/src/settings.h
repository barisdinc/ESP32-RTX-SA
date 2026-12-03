/* The settings that survive a reset: one record in the first sector of the `nvs` partition (0x9000). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum rtx_mode { MODE_CW, MODE_USB, MODE_LSB, MODE_AM, MODE_FM, MODE_COUNT };

struct settings {
    uint32_t dial_hz;
    uint8_t mode;     /* enum rtx_mode */
    uint8_t atten_db; /* output level below the maximum, 0 .. ATTEN_MAX_DB */
    uint8_t wpm;      /* CW speed */
    uint8_t sh1106;   /* display: 1 SH1106 (1.3 inch modules), 0 SSD1306 (0.96 inch) */
};

#define DIAL_MIN_HZ 2320000000u /* the 13 cm band as far as the transmitter reaches (TX_MIN_HZ); the band itself starts at 2300 MHz */
#define DIAL_MAX_HZ 2450000000u
#define ATTEN_MAX_DB 17
#define WPM_MIN 5
#define WPM_MAX 40

extern struct settings settings; /* in effect */

void settings_load(const struct settings *defaults); /* the saved record if it is valid, else the defaults */
bool settings_save(void);                            /* erases and writes one sector: about 50 ms, only with the carrier off */
