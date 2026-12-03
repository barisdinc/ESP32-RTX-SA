/* Receiver: PHY calibration, LO tuning, the ADC IQ path and its settings. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Settings at boot. */
#define RADIO_LO_HZ 2440000000u /* LO frequency; the stream covers LO +-40 MHz */
#ifndef RADIO_GAIN
#define RADIO_GAIN 24           /* receive gain selector (not dB) */
#endif

/*
 * Calibrates the PHY, tunes the RF PLL and routes baseband IQ to the sample
 * dump engine with the boot settings: 80 Msps, 40 MHz analog width, RC
 * filter code 0 and both gain stages from the gain selector. Returns one of
 * ESP_RADIO_* from control.h.
 */
unsigned radio_init(void);

/*
 * Changes one setting (op ESP_SET_*, value in its control.h encoding) with
 * the dump engine stopped, and reconfigures the receive path. Returns a
 * CTL_* status; *effective is the value now in effect.
 */
unsigned radio_set(unsigned op, uint32_t value, uint32_t *effective);

/* Settings in effect, indexed by ESP_STAT_LO_HZ..ESP_STAT_SDM_WORD; 0 otherwise. */
uint32_t radio_stat(unsigned index);

#ifdef ESPDR_TX
/*
 * Transmitter (TX=1 builds only, protocol/transmit.h). radio_tx_set() takes the parameter ops, radio_tx_begin() prepares the PLL with
 * the receiver released, radio_tx_run() keys the carrier and plays the stream until it ends and returns the summary for the final
 * response; the receiver is set up again before it returns.
 */
unsigned radio_tx_set(unsigned op, uint32_t arg);
unsigned radio_tx_begin(uint32_t *word);
uint32_t radio_tx_temp(unsigned range); /* TX_OP_TEMP */
uint32_t radio_tx_run(void);
#ifdef ESPDR_BEACON
/* Stand-alone transceiver (ESP32-RTX-SA): tune to hz (PLL word in *word), carrier on/off, gain code and low byte of the PLL word. */
bool radio_beacon_tune(uint32_t hz, uint32_t *word);
void radio_beacon_key(bool on);
void radio_beacon_write(unsigned gain, uint8_t word_low);
/* Back to the receiver (carrier off), LO at lo_hz; the LO in effect (integer Hz) in *effective_hz. */
bool radio_beacon_receive(uint32_t lo_hz, uint32_t *effective_hz);
#endif
#endif

/* The dump engine's control word for the selected sample rate (not running),
 * and the pairs it writes per 16 MHz system timer tick. */
uint32_t radio_dump_control(void);
unsigned radio_pairs_per_tick(void);
