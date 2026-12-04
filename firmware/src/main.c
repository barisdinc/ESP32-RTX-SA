/*
 * ESP32-RTX-SA: stand-alone 13 cm transceiver, booted from the flash, no host. One image; PTT decides what the radio does.
 *
 *   at every reset   receives
 *   PTT released     receives the selected mode (rx.c): USB, LSB, CW, AM or FM, audio as PWM on RX_AUDIO_GPIO
 *   PTT low          transmits in the selected mode: USB, LSB, AM or FM voice from the microphone on MIC_GPIO, or in CW a carrier
 *                    for as long as PTT is held (a straight key)
 *   front panel      display, encoder and buttons (panel.c): frequency, mode, level, CW speed, display type, QO-100, and
 *                    SEND CQ, which sends CW_MESSAGE in Morse
 *   QO-100 tuning    (a setting) PTT held sends QO_SEND_TICKS of carrier, then listens for QO_LISTEN_TICKS, and again: the
 *                    satellite's return of each send arrives about 250 ms after it. Transmits at dial + tx_off_hz and receives at
 *                    dial + rx_off_hz (the downlink converted to 2.4 GHz by an LNB with an 8089.5 MHz LO, its error in rx_off_hz)
 *
 * Transmitting, the carrier is the ESP32-S3's own PHY test tone, steered 40 000 times a second in frequency (the low byte of the PLL
 * word) and in level (the gain code): polar modulation, as found and measured in esp32-sdr-trx by Jochen Hammes (jochenhammes), on
 * the radio bring-up of eSpDR by h0m3us3r. Everything runs in one 40 kHz loop on core 0: the panel, a microphone sample every fifth
 * tick (8 kHz) and one update of the carrier.
 * Receiving, both cores capture and decimate the radio's IQ (capture.c, from esp32-sdr-trx); core 0 demodulates it and runs the
 * same 40 kHz panel and PTT tick between its blocks.
 */
#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "fastmath.h"
#include "esp_rom_regi2c.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter" /* ESP-IDF's ADC headers */
#include "hal/adc_ll.h"
#include "hal/regi2c_ctrl_ll.h"
#include "hal/sar_ctrl_ll.h"
#pragma GCC diagnostic pop
#include "lo_plan.h"
#include "panel.h"
#include "platform.h"
#include "radio.h"
#include "rx.h"
#include "settings.h"
#include "soc/gpio_reg.h"
#include "soc/io_mux_reg.h"
#include "soc/system_reg.h"
#include "transmit.h"

/* ---- configuration ------------------------------------------------------------------------------------------------- */

#define CW_MESSAGE "CQ CQ CQ DE TANET-777 TANET-777 KN"

/* The settings until the first save from the panel (settings.c keeps them in the flash). */
#define DEFAULT_HZ 2400277000u
#define DEFAULT_MODE MODE_USB
#define DEFAULT_WPM 15
#define DEFAULT_SH1106 1 /* 1: SH1106 (1.3 inch modules), 0: SSD1306 (0.96 inch); also selectable on the panel */

#define XTAL_PPB 0 /* crystal correction in parts per billion, e.g. -5400 for -5.4 ppm (espdr-tx --ppm) */

#define MIC_GPIO 1 /* ADC1 channel 0 */
#define MIC_CHANNEL 0
#define PTT_GPIO 4

#define SSB_CARRIER 0.0f /* the carrier's share of the peak envelope in USB and LSB (espdr-tx's default: 0.05) */
/* SSB pauses: the weakest gain code is only 13-15 dB under the strongest, so a quiet envelope cannot go lower and leaves a carrier.
 * The tone is switched off once the envelope (before PWR) stays under that code for GATE_TICKS, and on again when it rises. */
#define SSB_GATE 1 /* 0 = off */
#define GATE_TICKS 800u /* 20 ms */
#define AM_DEPTH 1.6f      /* the AGC holds the speech peaks near 0.5: about 80 % modulation */
#define FM_DEV_HZ 5000.0f  /* deviation at full scale; the speech peaks reach about 2.5 kHz */
#define MIC_MAX_GAIN 20.0f /* AGC: at most 26 dB; a microphone module with a preamplifier (MAX9814, MAX4466) is expected */

/* Thermal drift correction, as espdr-tx --thermal sensor --drift 210 (esp32-sdr-trx: src/espdr/thermal.py, radio_tx_run()). The model
 * numbers are espdr.thermal.DEFAULT (board 1 of esp32-sdr-trx); a board's own fit (scripts/drift/fit_thermal.py there) goes here.
 * Set XTAL_PPB again when you change them. */
#define THERMAL 1              /* 0 = off */
#define DRIFT_HZ 210.0f        /* switch-on step that decays within a second (espdr-tx --drift) */
#define TH_T0 47.09f           /* turning point of the crystal, C on the chip's sensor scale */
#define TH_K 19.47f            /* Hz per C^2 at 2350 MHz */
#define TH_K3 0.0f             /* Hz per C^3 at 2350 MHz */
#define TH_T_INF 58.0f         /* temperature the chip heads to while it transmits */
#define TH_TAU_CHIP 137.0f     /* s */
#define TH_TAU_XTAL 0.5f       /* s */
#define TH_EARLY_HZ 1118.0f    /* slow rise at the switch-on: EARLY_HZ * (1 - exp(-t / EARLY_TAU)), Hz at 2350 MHz */
#define TH_EARLY_TAU 67.0f     /* s */

/* ---- timing -------------------------------------------------------------------------------------------------------- */

#define CPU_HZ 240000000u
#define TICK_HZ 40000u
#define TICK_CYCLES (CPU_HZ / TICK_HZ)
#define AUDIO_DIV 5                                /* 8 kHz audio */
#define RAMP_TICKS 200u                            /* 5 ms rise and fall of a CW element */
#define LEAD_TICKS 800u                            /* 20 ms of plain carrier before the voice, as espdr-tx */
#define DEBOUNCE_TICKS 800u                        /* 20 ms */
#define RETRY_TICKS TICK_HZ                        /* retune after a failed tune once a second */
#define QO_SEND_TICKS (TICK_HZ / 5)                /* QO-100 tuning: 200 ms of carrier, over before its return (~250 ms) starts */
#define QO_LISTEN_TICKS (TICK_HZ * 4 / 5)          /* then 800 ms of listening */

#define Q4_PER_RADIAN 222.52f /* TICK_HZ / (2 pi) / (30 MHz / 65536 / 16) */
#define MAX_Q4 ((TX_MAX_STEPS - 2) * 16)
#define FM_Q4 (FM_DEV_HZ / (30e6f / 65536 / 16)) /* 1/16 word steps at full scale */

/* ---- frequency ----------------------------------------------------------------------------------------------------- */

/* Where the radio transmits and receives: the dial, moved by the offsets in QO-100 mode. */
static uint32_t tx_hz(void) { return settings.dial_hz + (settings.qo100 ? settings.tx_off_hz : 0); }
static uint32_t rx_hz(void) { return settings.dial_hz + (settings.qo100 ? settings.rx_off_hz : 0); }

static uint32_t word;
static int32_t static_q16; /* dial frequency minus the PLL word, in word steps, Q16 */
static bool tuned, keyed;
static bool gated;          /* SSB_GATE: the tone is off for a pause */
static uint32_t gate_quiet; /* SSB_GATE: updates in a row under the weakest gain code */
static int32_t fb1, fb2;  /* error feedback of the 1/16 steps, Q16 */
static int32_t thermal_q16; /* thermal drift correction in word steps, Q16 */

static void key(bool on)
{
    if (on == keyed)
        return;
    radio_beacon_key(on);
    keyed = on;
    fb1 = fb2 = 0;
}

static void set_frequency(uint32_t hz)
{
    uint32_t want = (uint32_t)((int64_t)hz + (int64_t)hz * XTAL_PPB / 1000000000);
    struct esp32s3_lo_plan plan;
    if (!esp32s3_plan_lo(want, ESP32S3_LO_NORMAL, &plan))
        return;
    int32_t q16 = (int32_t)((((int64_t)want << 28) + 937500) / 1875000 - ((int64_t)(32u * 65536u + plan.sdm_word) << 16)); /* want * 2^32 / 30 MHz */
    if (tuned && (plan.sdm_word >> 8) == (word >> 8)) { /* same upper bytes: the low byte follows with the next update */
        word = plan.sdm_word;
        static_q16 = q16;
        return;
    }
    bool was_keyed = keyed;
    key(false);
    tuned = radio_beacon_tune(want, &word);
    static_q16 = q16;
    if (was_keyed && tuned)
        key(true);
}

/* One carrier update: gain code and frequency offset (1/16 word steps) with second-order error feedback, as radio_tx_run(). */
static void emit(unsigned gain, int32_t q4)
{
    int32_t base = (int32_t)(word & 0xFF);
    q4 = q4 > MAX_Q4 ? MAX_Q4 : q4 < -MAX_Q4 ? -MAX_Q4 : q4;
    int32_t v = q4 * 4096 + static_q16 + thermal_q16;
    int32_t lo = (2 - base) * 65536, hi = (253 - base) * 65536; /* never carry into the next byte of the word */
    v = v < lo ? lo : v > hi ? hi : v;
    int32_t u = v - 2 * fb1 + fb2;
    int32_t w = (u + 0x8000) >> 16;
    fb2 = fb1;
    fb1 = w * 65536 - u;
    int32_t low = base + w;
    radio_beacon_write(gain, (uint8_t)(low < 0 ? 0 : low > 255 ? 255 : low));
}

/* ---- PTT ----------------------------------------------------------------------------------------------------------- */

struct button {
    unsigned gpio, count;
    bool down;
};

/* Debounced: down follows the pin (low) after DEBOUNCE_TICKS. */
static void button_poll(struct button *b, uint32_t in)
{
    bool low = !(in & (1u << b->gpio));
    if (low == b->down) {
        b->count = 0;
        return;
    }
    if (++b->count >= DEBOUNCE_TICKS) {
        b->count = 0;
        b->down = low;
    }
}

/* ---- microphone (SAR ADC1, RTC controller, as ESP-IDF's adc_oneshot) ---------------------------------------------------- */

static uint32_t adc_read_blocking(void)
{
    adc_oneshot_ll_start(ADC_UNIT_1);
    uint32_t t = cpu_cycles();
    while (!adc_oneshot_ll_get_event(ADC_LL_EVENT_ADC1_ONESHOT_DONE) && cpu_cycles() - t < 240000u) {
    }
    return adc_oneshot_ll_get_raw_result(ADC_UNIT_1);
}

static void set_init_code(uint32_t code)
{
    esp_rom_regi2c_write_mask(I2C_SAR_ADC, I2C_SAR_ADC_HOSTID, ADC_SAR1_INITIAL_CODE_HIGH_ADDR, ADC_SAR1_INITIAL_CODE_HIGH_ADDR_MSB,
                              ADC_SAR1_INITIAL_CODE_HIGH_ADDR_LSB, (uint8_t)(code >> 8));
    esp_rom_regi2c_write_mask(I2C_SAR_ADC, I2C_SAR_ADC_HOSTID, ADC_SAR1_INITIAL_CODE_LOW_ADDR, ADC_SAR1_INITIAL_CODE_LOW_ADDR_MSB,
                              ADC_SAR1_INITIAL_CODE_LOW_ADDR_LSB, (uint8_t)code);
}

static void mic_init(void)
{
    REG(GPIO_ENABLE_W1TC_REG) = 1u << MIC_GPIO;
    REG(PERIPHS_IO_MUX_GPIO0_U + 4 * MIC_GPIO) = PIN_FUNC_GPIO << MCU_SEL_S; /* no pulls, input buffer off */
    REG(SYSTEM_PERIP_CLK_EN0_REG) |= SYSTEM_APB_SARADC_CLK_EN;
    REG(SYSTEM_PERIP_RST_EN0_REG) |= SYSTEM_APB_SARADC_RST;
    REG(SYSTEM_PERIP_RST_EN0_REG) &= ~SYSTEM_APB_SARADC_RST;
    regi2c_ctrl_ll_i2c_sar_periph_enable();
    sar_ctrl_ll_set_power_mode(SAR_CTRL_LL_POWER_ON);
    adc_ll_set_sar_clk_div(ADC_UNIT_1, ADC_LL_SAR_CLK_DIV_DEFAULT(ADC_UNIT_1));
    adc_oneshot_ll_output_invert(ADC_UNIT_1, false);
    adc_oneshot_ll_set_atten(ADC_UNIT_1, MIC_CHANNEL, ADC_ATTEN_DB_12);
    adc_oneshot_ll_set_channel(ADC_UNIT_1, MIC_CHANNEL);
    adc_ll_set_controller(ADC_UNIT_1, ADC_LL_CTRL_RTC);
    esp_rom_regi2c_write_mask(I2C_SAR_ADC, I2C_SAR_ADC_HOSTID, ADC_SAR1_DREF_ADDR, ADC_SAR1_DREF_ADDR_MSB, ADC_SAR1_DREF_ADDR_LSB, 4);

    /* Offset self-calibration against the internal ground (adc_hal_self_calibration, one pass). */
    esp_rom_regi2c_write_mask(I2C_SAR_ADC, I2C_SAR_ADC_HOSTID, ADC_SAR1_ENCAL_GND_ADDR, ADC_SAR1_ENCAL_GND_ADDR_MSB,
                              ADC_SAR1_ENCAL_GND_ADDR_LSB, 1);
    uint32_t low = 0, high = 4096;
    while (high - low > 1) {
        uint32_t mid = (low + high) / 2;
        set_init_code(mid);
        if (adc_read_blocking() == 0)
            high = mid;
        else
            low = mid;
    }
    set_init_code(high);
    esp_rom_regi2c_write_mask(I2C_SAR_ADC, I2C_SAR_ADC_HOSTID, ADC_SAR1_ENCAL_GND_ADDR, ADC_SAR1_ENCAL_GND_ADDR_MSB,
                              ADC_SAR1_ENCAL_GND_ADDR_LSB, 0);
    adc_oneshot_ll_start(ADC_UNIT_1);
}

/* ---- audio: DC block, 300 .. 2700 Hz, AGC, Hilbert transform (all at 8 kHz) -------------------------------------------- */

struct biquad {
    float b0, b1, b2, a1, a2, s1, s2;
};

static float biquad(struct biquad *f, float x)
{
    float y = f->b0 * x + f->s1;
    f->s1 = f->b1 * x - f->a1 * y + f->s2;
    f->s2 = f->b2 * x - f->a2 * y;
    return y;
}

static struct {
    float dc, env, x[31];
    struct biquad hp, lp;
    float zr[2], zi[2]; /* the last two analytic samples (8 kHz) with the carrier, [1] newest */
    float xa[2];        /* the last two audio samples, [1] newest */
} audio = {
    .dc = 2048, /* Butterworth, 2nd order, 8 kHz (scipy.signal.butter) */
    .hp = {0.84645925f, -1.69291851f, 0.84645925f, -1.66920314f, 0.71663387f, 0, 0},
    .lp = {0.47491774f, 0.94983549f, 0.47491774f, 0.65193845f, 0.24773253f, 0, 0},
};

/* Hilbert transformer, 31 taps, Hamming window: the taps at +1, +3 .. +15 (those at -k are their negatives). */
static const float hilbert[8] = {0.6302204f, 0.1935638f, 0.0980394f, 0.0534836f, 0.0281423f, 0.0134385f, 0.0058652f, 0.0033953f};

static void audio_sample(void)
{
    float raw = 2048;
    if (adc_oneshot_ll_get_event(ADC_LL_EVENT_ADC1_ONESHOT_DONE))
        raw = (float)adc_oneshot_ll_get_raw_result(ADC_UNIT_1);
    adc_oneshot_ll_start(ADC_UNIT_1);
    audio.dc += (raw - audio.dc) * (1.0f / 1024);
    float x = biquad(&audio.lp, biquad(&audio.hp, (raw - audio.dc) * (1.0f / 2048)));

    float m = absf(x);
    audio.env = m > audio.env ? m : audio.env * 0.99985f; /* fast attack, about 0.8 s release */
    float lowest = 0.5f / MIC_MAX_GAIN;
    x *= 0.5f / (audio.env > lowest ? audio.env : lowest);
    x = x > 1 ? 1 : x < -1 ? -1 : x;

    for (unsigned i = 30; i; i--)
        audio.x[i] = audio.x[i - 1];
    audio.x[0] = x;
    float q = 0;
    for (unsigned k = 0; k < 8; k++)
        q += hilbert[k] * (audio.x[15 + 2 * k + 1] - audio.x[15 - 2 * k - 1]);
    float i = audio.x[15], m2 = i * i + q * q;
    if (m2 > 1) {
        float s = rsqrtf(m2);
        i *= s;
        q *= s;
    }
    audio.xa[0] = audio.xa[1];
    audio.xa[1] = audio.x[15]; /* AM and FM: the audio, delayed as the Hilbert transform's output */
    audio.zr[0] = audio.zr[1];
    audio.zi[0] = audio.zi[1];
    audio.zr[1] = SSB_CARRIER + (1 - SSB_CARRIER) * i;
    audio.zi[1] = (1 - SSB_CARRIER) * q;
}

/* Envelope squared (1 = the peak) -> gain code (64 strongest .. 127 weakest), from the measured curve in txmodes.GAIN_CURVE:
 * the boundaries between codes 64|65 .. 126|127. */
static const float gain_bounds[63] = {
    0.970510f, 0.914113f, 0.860994f, 0.810650f, 0.762957f, 0.718070f, 0.675046f, 0.633870f, 0.595205f, 0.560402f, 0.529054f,
    0.499459f, 0.469714f, 0.440048f, 0.412256f, 0.386367f, 0.362243f, 0.339625f, 0.318787f, 0.299571f, 0.281514f, 0.265766f,
    0.252058f, 0.239056f, 0.223958f, 0.207253f, 0.191793f, 0.179061f, 0.168655f, 0.158855f, 0.148423f, 0.137562f, 0.127497f,
    0.119307f, 0.112720f, 0.106496f, 0.099541f, 0.092045f, 0.085114f, 0.078825f, 0.073114f, 0.067816f, 0.063265f, 0.059361f,
    0.055697f, 0.052966f, 0.051050f, 0.049204f, 0.046630f, 0.043451f, 0.040489f, 0.037569f, 0.034714f, 0.032075f, 0.029842f,
    0.027958f, 0.026192f, 0.024755f, 0.023605f, 0.022508f, 0.020893f, 0.018880f, 0.017061f};

static unsigned gain_code(float level2)
{
    unsigned lo = 0, hi = 63; /* first bound below level2 */
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (gain_bounds[mid] < level2)
            hi = mid;
        else
            lo = mid + 1;
    }
    return TX_GAIN_STRONGEST + lo;
}

/* ---- CW ------------------------------------------------------------------------------------------------------------ */

static const char *const morse_letters[26] = {".-",   "-...", "-.-.", "-..",  ".",   "..-.", "--.",  "....", "..",
                                              ".---", "-.-",  ".-..", "--",   "-.",  "---",  ".--.", "--.-", ".-.",
                                              "...",  "-",    "..-",  "...-", ".--", "-..-", "-.--", "--.."};
static const char *const morse_digits[10] = {"-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----."};

static const char *morse(char c)
{
    if (c >= 'A' && c <= 'Z')
        return morse_letters[c - 'A'];
    if (c >= '0' && c <= '9')
        return morse_digits[c - '0'];
    if (c == '-')
        return "-....-";
    if (c == '/')
        return "-..-.";
    return 0;
}

/* The message as elements: bit 7 key down, bits 0..6 length in dots. */
static uint8_t cw_elements[512];
static unsigned cw_count;

static void cw_build(void)
{
    for (const char *p = CW_MESSAGE; *p && cw_count < sizeof(cw_elements) - 16; p++) {
        if (*p == ' ') {
            cw_elements[cw_count++] = 4; /* 3 after the letter + 4 = a word gap of 7 */
            continue;
        }
        for (const char *s = morse(*p); s && *s; s++) {
            cw_elements[cw_count++] = 0x80 | (*s == '-' ? 3 : 1);
            cw_elements[cw_count++] = s[1] ? 1 : 3;
        }
    }
}

/* ---- thermal drift ------------------------------------------------------------------------------------------------- */

#define THERMAL_TICKS 400u /* the correction is recomputed every 10 ms */

static struct {
    float start_c, ec, ex, ee, ed; /* exp(-t / tau) of the chip, the crystal, the early rise and the switch-on step */
    unsigned ticks;
} th;

/* exp(-THERMAL_TICKS / TICK_HZ / tau): Taylor series, the argument is at most 0.02 */
static float decay(float tau)
{
    float x = -(float)THERMAL_TICKS / TICK_HZ / tau;
    return 1 + x * (1 + x * (0.5f + x * (1.0f / 6 + x * (1.0f / 24))));
}

/* The chip's temperature in C, as espdr.txlink chip_temperature(): range 2, range 1 when it saturates. */
static float chip_temperature(void)
{
    float c = 0;
    for (unsigned range = 2; range >= 1; range--) {
        uint32_t v = radio_tx_temp(range);
        c = 0.4386f * (float)(v & 0xFFFFFF) / 16 - 27.88f * ((float)(v >> 24) - 2) - 20.52f;
        if (c < 70)
            break;
    }
    return c;
}

/* The opposite of espdr.thermal.error_hz() plus the decaying switch-on step, at the dial frequency. */
static void thermal_update(void)
{
    float d = TH_T_INF - th.start_c;
    float xtal = TH_T_INF - d * (TH_TAU_CHIP * th.ec - TH_TAU_XTAL * th.ex) / (TH_TAU_CHIP - TH_TAU_XTAL);
    float x = xtal - TH_T0;
    float e = (TH_K * x * x + TH_K3 * x * x * x + TH_EARLY_HZ * (1 - th.ee)) * ((float)settings.dial_hz / 2350e6f) + DRIFT_HZ * th.ed;
    float q16 = -e * (65536.0f * 65536.0f / 30e6f);
    thermal_q16 = (int32_t)(q16 + (q16 < 0 ? -0.5f : 0.5f));
}

/* At the start of a transmission (carrier off): read the sensor, start the clock. The sensor shares the SAR ADC with the microphone. */
static void thermal_start(void)
{
    if (!THERMAL)
        return;
    th.start_c = chip_temperature();
    mic_init();
    th.ec = th.ex = th.ee = th.ed = 1;
    th.ticks = 0;
    thermal_update();
}

static void thermal_tick(void)
{
    if (!THERMAL || ++th.ticks < THERMAL_TICKS)
        return;
    th.ticks = 0;
    th.ec *= decay(TH_TAU_CHIP);
    th.ex *= decay(TH_TAU_XTAL);
    th.ee *= decay(TH_EARLY_TAU);
    th.ed *= decay(0.8192f); /* radio_tx_run(): c -= c >> 15 per update at 40 kHz */
    thermal_update();
}

/* ---- main loop ----------------------------------------------------------------------------------------------------- */

static void input_pin(unsigned gpio)
{
    REG(GPIO_ENABLE_W1TC_REG) = 1u << gpio;
    REG(PERIPHS_IO_MUX_GPIO0_U + 4 * gpio) = (PIN_FUNC_GPIO << MCU_SEL_S) | FUN_IE | FUN_PU;
}

/* Power ratio of the output level setting, 0 .. -17 dB. */
static const float level_ratio[ATTEN_MAX_DB + 1] = {1.000000f, 0.794328f, 0.630957f, 0.501187f, 0.398107f, 0.316228f,
                                                    0.251189f, 0.199526f, 0.158489f, 0.125893f, 0.100000f, 0.079433f,
                                                    0.063096f, 0.050119f, 0.039811f, 0.031623f, 0.025119f, 0.019953f};

/* Gain code of a CW element at `ticks` from its nearest edge: a RAMP_TICKS rise and fall. */
static unsigned cw_gain(unsigned full, uint32_t ticks)
{
    if (ticks >= RAMP_TICKS)
        return full;
    return full + (TX_GAIN_WEAKEST - full) * (RAMP_TICKS - ticks) / RAMP_TICKS;
}

enum state { IDLE, CQ, TX }; /* IDLE: receiving */

/* ---- receiver ------------------------------------------------------------------------------------------------------ */

static struct button ptt = {.gpio = PTT_GPIO};
static bool save_pending, cq_pending;
static uint32_t rx_lo_hz;
static uint32_t listen_ticks; /* QO-100 tuning: listening left before the next send while PTT is held; 0: no limit */

/* The frequency to program for `hz`, with XTAL_PPB; float, because it also runs while receiving (no 64-bit helpers there). */
static uint32_t corrected(uint32_t hz) { return hz + (int32_t)((float)hz * (XTAL_PPB * 1e-9f)); }

static int temperature_c(void) { return THERMAL ? (int)(th.start_c + 0.5f) : -1000; }

/* Core 0, between the decimator's blocks, at TICK_HZ: PTT and the panel. Anything the receiver cannot do on the fly stops it. */
static void rx_tick(void)
{
    uint32_t in = REG(GPIO_IN_REG);
    button_poll(&ptt, in);
    unsigned ev = panel_tick(in, PANEL_RX, temperature_c());
    /* A confirmed change is saved, and the receiver restarts with it (the mode filter is designed outside a run). */
    bool retune = (ev & PANEL_TUNE) && !(ev & PANEL_SAVE) && !rx_tune((int32_t)(corrected(rx_hz()) - rx_lo_hz), settings.mode);
    save_pending |= (ev & PANEL_SAVE) != 0;
    cq_pending |= (ev & PANEL_SEND_CQ) != 0;
    if (listen_ticks) {
        if (!ptt.down)
            listen_ticks = 0; /* released: receive on */
        else
            listen_ticks--; /* at 0 the next send starts */
    }
    if ((ptt.down && !listen_ticks) || save_pending || cq_pending || retune)
        rx_stop();
}

/* Receives until PTT (in QO-100 tuning: the end of the listening), SEND CQ, a save or a retune outside the passband; the LO sits
 * RX_LO_OFFSET_HZ below the receive frequency. */
static void receive(void)
{
    uint32_t want = corrected(rx_hz());
    if (!radio_beacon_receive(want - RX_LO_OFFSET_HZ, &rx_lo_hz) || !rx_tune((int32_t)(want - rx_lo_hz), settings.mode)) {
        for (unsigned i = 0; i < TICK_HZ / 100; i++) { /* the PLL did not lock: 10 ms of panel and PTT, then again */
            delay_us(TICK_CYCLES / (CPU_HZ / 1000000));
            rx_tick();
        }
        return;
    }
    rx_run(rx_tick, TICK_HZ);
}

void app_main(void)
{
    static const struct settings defaults = {
        .dial_hz = DEFAULT_HZ, .mode = DEFAULT_MODE, .atten_db = 0, .wpm = DEFAULT_WPM, .sh1106 = DEFAULT_SH1106};
    platform_init();
    settings_load(&defaults);
    radio_init();
    input_pin(PTT_GPIO);
    panel_init();
    rx_init();
    start_core1(); /* core1_main() in capture.c: core 1's half of every receive run */
    mic_init();
    cw_build();
    set_frequency(tx_hz());
    thermal_start();

    enum state state = IDLE;
    unsigned cw_index = 0, audio_phase = 0, gain_prev = TX_GAIN_WEAKEST, fade = 0;
    uint32_t element_ticks = 0, element_length = 0, dot_ticks = TICK_HZ * 12u / 10u / settings.wpm, tx_ticks = 0, retry = 0;
    uint32_t next = cpu_cycles();
    for (;;) {
        if (state == IDLE) {
            if (save_pending) { /* with the receiver stopped: the flash erase blocks */
                save_pending = false;
                settings_save();
            }
            if ((!ptt.down || listen_ticks) && !cq_pending)
                receive();
            if (ptt.down && !listen_ticks) {
                state = TX;
                tx_ticks = 0;
                fade = 0;
                gated = false;
                gate_quiet = 0;
            } else if (cq_pending) {
                state = CQ;
                cw_index = 0;
                element_ticks = element_length = 0;
                dot_ticks = TICK_HZ * 12u / 10u / settings.wpm;
            }
            cq_pending = false;
            if (state == IDLE)
                continue;
            tuned = false; /* the receiver had the PLL */
            set_frequency(tx_hz());
            thermal_start();
            next = cpu_cycles();
            continue;
        }
        while ((int32_t)(cpu_cycles() - next) < 0) {
        }
        next += TICK_CYCLES;
        if ((int32_t)(cpu_cycles() - next) > (int32_t)(10 * TICK_CYCLES))
            next = cpu_cycles(); /* after a retune or a save: do not try to catch up */

        uint32_t in = REG(GPIO_IN_REG);
        button_poll(&ptt, in);
        if (++audio_phase == AUDIO_DIV) {
            audio_phase = 0;
            audio_sample();
        }
        unsigned ev = panel_tick(in, state == CQ ? PANEL_CQ : PANEL_TX, temperature_c());
        if (ev & PANEL_TUNE)
            set_frequency(tx_hz());
        if (ev & PANEL_SAVE)
            save_pending = true;
        if (!tuned && ++retry >= RETRY_TICKS) {
            retry = 0;
            set_frequency(tx_hz());
        }

        if (ptt.down && state != TX) { /* PTT ends a CQ call */
            key(false);
            state = TX;
            tx_ticks = 0;
            fade = 0;
            gated = false;
            gate_quiet = 0;
        }

        float level = level_ratio[settings.atten_db];
        unsigned full = gain_code(level);
        switch (state) {
        case IDLE: /* receive() at the top of the loop; the settings are saved there */
            break;
        case CQ:
            thermal_tick();
            if (element_ticks >= element_length) { /* next element */
                key(false);
                if (cw_index >= cw_count) {
                    state = IDLE;
                    break;
                }
                uint8_t e = cw_elements[cw_index++];
                element_ticks = 0;
                element_length = (e & 0x7F) * dot_ticks;
                if ((e & 0x80) && tuned)
                    key(true);
            }
            if (keyed) {
                uint32_t edge = element_ticks < element_length - element_ticks ? element_ticks : element_length - element_ticks;
                emit(cw_gain(full, edge), 0);
            }
            element_ticks++;
            break;
        case TX:
            thermal_tick();
            if (!ptt.down || (settings.qo100 && tx_ticks >= QO_SEND_TICKS)) {
                if ((settings.mode == MODE_CW || settings.qo100) && keyed && fade < RAMP_TICKS) { /* key up: the falling edge first */
                    emit(cw_gain(full, RAMP_TICKS - ++fade), 0);
                    break;
                }
                key(false);
#if RX_DEBUG
                rx_debug_mark = cpu_cycles();
#endif
                if (settings.qo100 && ptt.down)
                    listen_ticks = QO_LISTEN_TICKS;
                state = IDLE;
                break;
            }
            if (!keyed && tuned && !gated)
                key(true);
            if (!keyed && !gated)
                break;
            tx_ticks++;
            if (settings.mode == MODE_CW || settings.qo100) { /* QO-100 tuning sends a plain carrier in every mode */
                emit(cw_gain(full, tx_ticks), 0);
                break;
            }
            if (tx_ticks <= LEAD_TICKS) {
                emit(TX_GAIN_WEAKEST, 0);
                break;
            }
            {
                float t = (float)(audio_phase + 1) * (1.0f / AUDIO_DIV); /* linear interpolation of the 8 kHz audio to the 40 kHz updates */
                if (settings.mode == MODE_AM) {
                    float x = audio.xa[0] + (audio.xa[1] - audio.xa[0]) * t;
                    float e = (1 + AM_DEPTH * x) * (1 / (1 + AM_DEPTH));
                    e = e < 0.02f ? 0.02f : e;
                    emit(gain_code(e * e * level), 0);
                } else if (settings.mode == MODE_FM) {
                    float f = (audio.xa[0] + (audio.xa[1] - audio.xa[0]) * t) * FM_Q4;
                    emit(full, (int32_t)(f + (f < 0 ? -0.5f : 0.5f)));
                } else { /* USB, or LSB with the analytic signal conjugated */
                    static float pr = 1, pi;
                    float sign = settings.mode == MODE_LSB ? -1.0f : 1.0f;
                    float zr = audio.zr[0] + (audio.zr[1] - audio.zr[0]) * t;
                    float zi = (audio.zi[0] + (audio.zi[1] - audio.zi[0]) * t) * sign;
                    float f = atan2_approx(zi * pr - zr * pi, zr * pr + zi * pi) * Q4_PER_RADIAN; /* angle of z * conj(previous) */
                    pr = zr;
                    pi = zi;
                    float z2 = zr * zr + zi * zi;
                    if (SSB_GATE) {
                        gate_quiet = z2 < gain_bounds[62] ? gate_quiet + 1 : 0;
                        if ((gate_quiet >= GATE_TICKS) != gated) {
                            gated = !gated;
                            key(!gated && tuned);
                        }
                        if (gated) { /* the PLL stays at the dial: the tone's leakage would sit at the last instantaneous frequency */
                            emit(TX_GAIN_WEAKEST, 0);
                            gain_prev = TX_GAIN_WEAKEST;
                            break;
                        }
                    }
                    emit(gain_prev, (int32_t)(f + (f < 0 ? -0.5f : 0.5f))); /* the gain path one update later, as espdr-tx */
                    gain_prev = gain_code(z2 * level);
                }
            }
            break;
        }
    }
}
