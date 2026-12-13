/* What capture.c needs from the sample path: implemented by rx.c (in esp32-sdr-trx by stream.c, which streams over USB). */
#pragma once

#include <stdint.h>

#include "dsp.h"

extern volatile uint32_t stream_abort; /* set when a run has failed: lanes stop waiting */
extern volatile uint32_t stream_slips; /* unit joins that were a few pairs off and were accepted */
extern dsp_config stream_cfg;

/* Resets the queue for a run. */
void stream_begin(void);

/* Decimates one capture unit and queues its samples in unit order. Core 0 calls stream_unit(), core 1 its copy in core 1's own
 * instruction bank, stream_unit_core1(). */
void stream_unit(uint32_t sequence, const uint32_t *cur, const uint32_t *prev, unsigned first, unsigned count,
                 uint32_t start, uint32_t out_start);
void stream_unit_core1(uint32_t sequence, const uint32_t *cur, const uint32_t *prev, unsigned first,
                       unsigned count, uint32_t start, uint32_t out_start);

/* Core 0's work between and inside its units: audio output, the front panel and the demodulator. Short and non-blocking. */
void stream_pump(void);
void stream_pump_core1(void); /* core 1's spare time in the same loop (ESP32-RTX-SA: the spectrum) */

/* At the end of a run, on core 0. */
void stream_finish(void);

/* Inline: lane 1 reads it from its own code bank. */
static inline const dsp_config *stream_config(void) { return &stream_cfg; }
