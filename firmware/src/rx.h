/*
 * Receiver: the two-core capture (capture.c) decimates the 16 Msps IQ of the radio to 250 ksps; core 0 shifts the station to zero
 * with a numerically controlled oscillator, filters and demodulates it (USB, LSB, CW, AM, FM) and plays the audio as PWM on
 * RX_AUDIO_GPIO (LEDC, 78 kHz carrier, 15.625 kHz sample rate).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define RX_AUDIO_GPIO 18
#define RX_RATE 250000           /* decimated IQ samples per second */
#define RX_LO_OFFSET_HZ 50000    /* the LO sits this far below the dial frequency, away from its own DC and spur */
#define RX_MIN_OFFSET_HZ 10000   /* tuned with the oscillator alone while the dial stays this far above the LO .. */
#define RX_MAX_OFFSET_HZ 100000  /* .. and below this */

#ifndef RX_DEBUG
#define RX_DEBUG 0 /* 1: rx.c sends its debug stream over USB (tools/rx_debug.py) */
#endif
#if RX_DEBUG
extern uint32_t rx_debug_mark; /* cpu_cycles() when the last transmission ended: the status reports the time to the next run */
/* In the status, counted by main.c: ticks that stopped a run for PTT, a paddle, a save, a retune; PLL not locked; the code of
 * the last run that ended by itself (ESP_FAIL_*); runs started */
extern uint16_t rx_debug_why[8];
#endif

void rx_init(void); /* PWM output and filter taps, once */

/* Sets the demodulator: the station's offset above the LO in Hz and its mode (settings.h MODE_*). False if the offset lies outside
 * RX_MIN_OFFSET_HZ .. RX_MAX_OFFSET_HZ: the LO must move. Callable while receiving. */
bool rx_tune(int32_t offset_hz, unsigned mode);

/*
 * Receives until rx_stop(). `tick` runs on core 0 at tick_hz (front panel, PTT) between the decimator's blocks; it must not call
 * the ROM (capture.c). Returns capture_run()'s status.
 */
unsigned rx_run(void (*tick)(void), uint32_t tick_hz);
void rx_stop(void);
/* The AGC's level: the audio's recent peak before the gain, from AGC_FLOOR (about 1/8600, no signal) up; 1 is full scale. */
float rx_level(void);
/* The audio volume, settings.volume: 0 (off) .. VOL_MAX, 2 dB a step; cheap when it did not change (every tick). */
void rx_volume(unsigned step);
