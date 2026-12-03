/* Continuous two-core acquisition; each unit is decimated and queued by stream.h (rx.c). */
#pragma once

#include <stdint.h>

/*
 * Captures until `seconds` have elapsed (0: until capture_stop is set).
 * Blocks on core 0 and returns 0 or an ESP_FAIL_* code.
 */
unsigned capture_run(unsigned seconds);

/* Set (on core 0, during a run) to end the run within a unit (about 1 ms); capture_run() clears it. */
extern volatile uint32_t capture_stop;

/* Statistics of the last run, indexed by ESP_STAT_*. */
uint32_t capture_stat(unsigned index);
