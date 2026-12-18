/* The settings that survive a reset: one record in the first sector of the `nvs` partition (0x9000). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum rtx_mode { MODE_CW, MODE_CWP, MODE_USB, MODE_LSB, MODE_AM, MODE_FM, MODE_COUNT }; /* CWP: CW from the paddle */

struct settings {
    uint32_t dial_hz;
    uint8_t mode;     /* enum rtx_mode */
    uint8_t wpm;      /* CW speed */
    uint8_t qo100;    /* 1: QO-100: the screen shows the downlink frequency */
    uint8_t eq[3];    /* transmit equaliser: LOW, MID, HIGH, 1 .. EQ_MAX, EQ_FLAT is flat, each step 3 dB */
    uint8_t thermal;  /* 1: thermal drift correction of the crystal (0 for a GPSDO reference) */
    uint8_t volume;   /* receive audio: 0 (off) .. VOL_MAX, 2 dB a step; VOL_DEFAULT is the level before there was a control */
    int32_t rx_off_hz; /* receive at dial + rx_off_hz (in every mode; e.g. corrects an LNB's error) */
    int32_t tx_off_hz; /* transmit at dial + tx_off_hz (in every mode) */
    uint32_t lo_khz;   /* the ADF4351's frequency (main.c) */
    uint8_t lo_power;  /* its output: 0 .. 3, -4, -1, +2, +5 dBm */
    uint8_t lo_ref;    /* its reference: lo_ref_mhz[lo_ref] */
};

static const uint8_t lo_ref_mhz[] = {10, 20, 25, 26, 40, 50, 100};
#define LO_REFS (sizeof(lo_ref_mhz) / sizeof(lo_ref_mhz[0]))
#define LO_MIN_KHZ 35000u   /* the ADF4351's output range */
#define LO_MAX_KHZ 4400000u
#define LO_POWERS 4

#define DIAL_MIN_HZ 2320000000u /* the 13 cm band as far as the transmitter reaches (TX_MIN_HZ); the band itself starts at 2300 MHz */
#define DIAL_MAX_HZ 2450000000u
#define QO100_DOWNLINK_HZ 8089500000ull /* downlink minus uplink of the QO-100 narrowband transponder (10489.5 - 2400 MHz) */
#define OFFSET_MAX_HZ 999990            /* RX and TX offsets: +-999.99 kHz in 10 Hz steps */
#define EQ_MAX 10
#define EQ_FLAT 5
#define VOL_MAX 20
#define VOL_DEFAULT 17
#define WPM_MIN 5
#define WPM_MAX 40

extern struct settings settings; /* in effect */

void settings_load(const struct settings *defaults); /* the saved record if it is valid, else the defaults */
bool settings_save(void);                            /* erases and writes one sector: about 50 ms, only with the carrier off */
