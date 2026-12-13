/*
 * The spectrum around the dial for the ILI9341 screen's waterfall: core 1 makes it in its spare time while the receiver runs
 * (capture.c's poll loop, stream_pump_core1()), from the 250 ksps queue that core 0 demodulates.
 *
 *   250 ksps -> oscillator (the dial to 0 Hz) -> 2 .. 5 half-band stages (/4 .. /32) -> 256-point FFT, Hann window
 *   -> power, averaged over the blocks made while the screen draws the line before -> SPEC_LINE levels, the lowest frequency first (at the top)
 *
 * Every step is short (a few microseconds): core 1 must not be late for its capture banks.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SPEC_LINE 240 /* levels a line: the screen's height, from +span/2 (first) to -span/2 */
#define SPEC_SPANS 4  /* 5, 10, 25, 50 kHz */
#define SPEC_LEVEL_MAX 9 /* the colour level: 1 .. 9, 3 dB a step; higher is brighter */
#define SPEC_LEVEL_DEFAULT 5

extern const uint8_t spectrum_khz[SPEC_SPANS];

/* Core 0. */
void spectrum_init(void);               /* before the receiver starts */
void spectrum_tune(int32_t offset_hz);  /* the dial, Hz above the LO (rx_tune()) */
void spectrum_span(unsigned span);      /* 0 .. SPEC_SPANS - 1; the first call turns the spectrum on */
void spectrum_level(unsigned level);    /* 1 .. SPEC_LEVEL_MAX: from the next line */
const uint8_t *spectrum_line(void);     /* a new line (0 .. 255 a level), or 0; kept until spectrum_done() */
void spectrum_done(void);

/* Core 1: one step; iq the 250 ksps queue (int16 I, Q), size pairs (a power of 2), head its write count. */
void spectrum_step(const int16_t *iq, unsigned size, uint32_t head);

#if RX_DEBUG
struct spectrum_stats {
    uint32_t lines, blocks, resyncs, steps, max_cycles;
};
extern struct spectrum_stats spectrum_stats;
#endif
