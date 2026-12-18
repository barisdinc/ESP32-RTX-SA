/*
 * ESP32-RTX-SA: stand-alone 13 cm transceiver, booted from the flash, no host. One image; PTT decides what the radio does.
 *
 *   at every reset   receives
 *   PTT released     receives the selected mode (rx.c): USB, LSB, CW, AM or FM, audio as PWM on RX_AUDIO_GPIO
 *   PTT low          transmits in the selected mode: USB, LSB, AM or FM voice from the microphone on MIC_GPIO, or in CW and CW-P a
 *                    carrier for as long as PTT is held (a straight key)
 *   paddle           in CW-P, DOT_GPIO and DASH_GPIO key an iambic keyer at the CW speed; the radio receives again after a word
 *                    gap without a paddle
 *   front panel      display, encoder and buttons (panel.c): frequency, mode, CW speed, QO-100 and the TX equaliser.
 *                    The transmitter always runs at full level (an amplifier or attenuator sets the power)
 *   QO-100           (a setting) the screen shows the downlink frequency; PTT transmits in the selected mode as usual
 *   RX/TX            TR_GPIO is high while transmitting (an external LNA / PA switch), and the board's RGB LED is green while
 *                    receiving and red while transmitting
 *   offsets          in every mode the radio transmits at dial + tx_off_hz and receives at dial + rx_off_hz (e.g. the error of an
 *                    LNB with an 8089.5 MHz LO that converts the QO-100 downlink to 2.4 GHz, in rx_off_hz)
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
#include "soc/gpio_sig_map.h"
#include "soc/io_mux_reg.h"
#include "soc/system_reg.h"
#include "transmit.h"

/* ---- configuration ------------------------------------------------------------------------------------------------- */

#define OLED_SH1106 1 /* display: 1 SH1106 (1.3 inch modules), 0 SSD1306 (0.96 inch); either shows, only 2 pixels apart */

/* The settings until the first save from the panel (settings.c keeps them in the flash). */
#define DEFAULT_HZ 2400277000u
#define DEFAULT_MODE MODE_USB
#define DEFAULT_WPM 15

#define XTAL_PPB 0 /* crystal correction in parts per billion, e.g. -5400 for -5.4 ppm (espdr-tx --ppm) */

#define MIC_GPIO 1 /* ADC1 channel 0 */
#define MIC_CHANNEL 0
#define PTT_GPIO 4
#define DOT_GPIO 10  /* CW-P paddle: dot contact to GND */
#define DASH_GPIO 11 /* CW-P paddle: dash contact to GND */
#define TR_GPIO 12   /* RX/TX switch for an external LNA and PA: high while transmitting, low while receiving */
/* The dev board's RGB LED (WS2812): green while receiving, red while transmitting. ESP32-S3-DevKitC-1 v1.0 and most copies
 * have it on GPIO 48, v1.1 on GPIO 38; both are driven, so either lights. 0: no LED. */
#define LED_GPIOS ((1u << (48 - 32)) | (1u << (38 - 32))) /* bits of GPIO 32 .. 53 */
#define LED_LEVEL 24 /* brightness, 0 .. 255 */
/* ADF4351 synthesiser (EVAL board): programmed at start-up to the LO of the settings (the panel's LO setup), after a save that
 * changed it, and again when its MUXOUT, a digital lock detect, stays low ADF_UNLOCK_TICKS; then not before another second.
 * The pull-up keeps an absent board "locked". */
#define ADF_CLK_GPIO 39
#define ADF_DATA_GPIO 40
#define ADF_LE_GPIO 41
#define ADF_CE_GPIO 42
#define ADF_MUX_GPIO PANEL_LO_LOCK
#define DEFAULT_LO_KHZ 1660500u
#define DEFAULT_LO_POWER 0 /* -4 dBm */
#define DEFAULT_LO_REF 2   /* 25 MHz, the EVAL board's */
#define ADF_UNLOCK_TICKS (TICK_HZ / 100) /* 10 ms */

#define SSB_CARRIER 0.0f /* the carrier's share of the peak envelope in USB and LSB (espdr-tx's default: 0.05) */
/* SSB pauses: the weakest gain code is only 13-15 dB under the strongest, so a quiet envelope cannot go lower and leaves a carrier.
 * The tone is switched off once the envelope stays under that code for GATE_TICKS, and on again when it rises. */
#define SSB_GATE 1 /* 0 = off */
#define GATE_TICKS 800u /* 20 ms */
#define AM_DEPTH 1.6f      /* the AGC holds the speech peaks near 0.5: about 80 % modulation */
#define FM_DEV_HZ 5000.0f  /* deviation at full scale; the speech peaks reach about 2.5 kHz */
#define MIC_MAX_GAIN 20.0f /* AGC: at most 26 dB; a microphone module with a preamplifier (MAX9814, MAX4466) is expected */

/* Thermal drift correction, as espdr-tx --thermal sensor --drift 210 (esp32-sdr-trx: src/espdr/thermal.py, radio_tx_run()). The model
 * numbers are espdr.thermal.DEFAULT (board 1 of esp32-sdr-trx); a board's own fit (scripts/drift/fit_thermal.py there) goes here.
 * Set XTAL_PPB again when you change them. Switched by the X field of the panel (settings.thermal, on by default): off for a board
 * fed from a GPSDO instead of its crystal. */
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
#define PADDLE_DEBOUNCE_TICKS 200u                 /* 5 ms */
#define RETRY_TICKS TICK_HZ                        /* retune after a failed tune once a second */

#define Q4_PER_RADIAN 222.52f /* TICK_HZ / (2 pi) / (30 MHz / 65536 / 16) */
#define MAX_Q4 ((TX_MAX_STEPS - 2) * 16)
#define FM_Q4 (FM_DEV_HZ / (30e6f / 65536 / 16)) /* 1/16 word steps at full scale */

/* ---- frequency ----------------------------------------------------------------------------------------------------- */

/* Where the radio transmits and receives: the dial, moved by the offsets. */
static uint32_t tx_hz(void) { return settings.dial_hz + settings.tx_off_hz; }
static uint32_t rx_hz(void) { return settings.dial_hz + settings.rx_off_hz; }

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

/* Debounced: down follows the pin (low) after `debounce` ticks. */
static void button_poll(struct button *b, uint32_t in, unsigned debounce)
{
    bool low = !(in & (1u << b->gpio));
    if (low == b->down) {
        b->count = 0;
        return;
    }
    if (++b->count >= debounce) {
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

COLD(mic_init) static void mic_init(void)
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
    struct biquad hp, lp, eq[3];
    uint8_t eq_level[3]; /* the levels whose taps eq[] holds; 0 at start: none */
    float zr[2], zi[2]; /* the last two analytic samples (8 kHz) with the carrier, [1] newest */
    float xa[2];        /* the last two audio samples, [1] newest */
} audio = {
    .dc = 2048, /* Butterworth, 2nd order, 8 kHz (scipy.signal.butter) */
    .hp = {0.84645925f, -1.69291851f, 0.84645925f, -1.66920314f, 0.71663387f, 0, 0},
    .lp = {0.47491774f, 0.94983549f, 0.47491774f, 0.65193845f, 0.24773253f, 0, 0},
};

/* Transmit equaliser (settings.eq): taps for levels 1 .. EQ_MAX, 3 dB a step around EQ_FLAT (-12 .. +15 dB). Audio EQ cookbook
 * (R. Bristow-Johnson), 8 kHz, shelves with slope 1; generated in Python. */
static const float eq_taps[3][EQ_MAX][5] = {
    {/* LOW: low shelf at 500 Hz */
     {0.82569939f, -1.32787542f, 0.55590512f, -1.24779028f, 0.46168965f},
     {0.86705640f, -1.36477407f, 0.56360052f, -1.30487395f, 0.49055704f},
     {0.90971156f, -1.39832473f, 0.56920669f, -1.35821888f, 0.51902409f},
     {0.95392352f, -1.42824918f, 0.57269543f, -1.40795857f, 0.54690957f},
     {1.00000000f, -1.45424359f, 0.57406192f, -1.45424359f, 0.57406192f},
     {1.04830207f, -1.47596588f, 0.57332643f, -1.49723657f, 0.60035781f},
     {1.09924953f, -1.49302147f, 0.57053699f, -1.53710780f, 0.62570018f},
     {1.15332751f, -1.50494702f, 0.56577293f, -1.57403148f, 0.65001598f},
     {1.21109451f, -1.51119195f, 0.55914980f, -1.60818263f, 0.67325364f},
     {1.27319222f, -1.51109715f, 0.55082570f, -1.63973451f, 0.69538056f},
    },
    {/* MID: peak at 1200 Hz, Q 0.9 */
     {0.64596927f, -0.61977219f, 0.40845016f, -0.61977219f, 0.05441943f},
     {0.72253643f, -0.67001445f, 0.41736025f, -0.67001445f, 0.13989668f},
     {0.80629566f, -0.71906032f, 0.41704283f, -0.71906032f, 0.22333849f},
     {0.89831119f, -0.76625484f, 0.40531940f, -0.76625484f, 0.30363059f},
     {1.00000000f, -0.81104374f, 0.37983003f, -0.81104374f, 0.37983003f},
     {1.11319998f, -0.85299487f, 0.33800157f, -0.85299487f, 0.45120155f},
     {1.24023984f, -0.89180726f, 0.27699330f, -0.89180726f, 0.51723313f},
     {1.38401327f, -0.92730890f, 0.19361885f, -0.92730890f, 0.57763212f},
     {1.54806127f, -0.95944532f, 0.08424461f, -0.95944532f, 0.63230588f},
     {1.73666716f, -0.98826209f, -0.05533526f, -0.98826209f, 0.68133190f},
    },
    {/* HIGH: high shelf at 2000 Hz */
     {0.50118723f, 0.19980915f, 0.10014250f, -0.39867167f, 0.19981056f},
     {0.59566214f, 0.17926028f, 0.11176320f, -0.30094288f, 0.18762851f},
     {0.70794578f, 0.14269749f, 0.12655538f, -0.20156557f, 0.17876422f},
     {0.84139514f, 0.08503698f, 0.14588036f, -0.10106665f, 0.17337913f},
     {1.00000000f, -0.00000000f, 0.17157288f, -0.00000000f, 0.17157288f},
     {1.18850223f, -0.12011793f, 0.20606148f, 0.10106665f, 0.17337913f},
     {1.41253754f, -0.28471893f, 0.25251117f, 0.20156557f, 0.17876422f},
     {1.67880402f, -0.50522412f, 0.31499150f, 0.30094288f, 0.18762851f},
     {1.99526231f, -0.79545456f, 0.39867448f, 0.39867167f, 0.19981056f},
     {2.37137371f, -1.17208382f, 0.51006740f, 0.49426365f, 0.21509364f},
    },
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
    for (unsigned b = 0; b < 3; b++) { /* before the AGC: the equaliser shapes the sound, the AGC keeps its level */
        unsigned l = settings.eq[b];
        if (l != audio.eq_level[b]) { /* new taps, the state carries on */
            const float *t = eq_taps[b][l - 1];
            audio.eq[b].b0 = t[0], audio.eq[b].b1 = t[1], audio.eq[b].b2 = t[2], audio.eq[b].a1 = t[3], audio.eq[b].a2 = t[4];
            audio.eq_level[b] = (uint8_t)l;
        }
        if (l != EQ_FLAT)
            x = biquad(&audio.eq[b], x);
    }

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
    if (!settings.thermal) {
        thermal_q16 = 0;
        return;
    }
    th.start_c = chip_temperature();
    mic_init();
    th.ec = th.ex = th.ee = th.ed = 1;
    th.ticks = 0;
    thermal_update();
}

static void thermal_tick(void)
{
    if (!settings.thermal || ++th.ticks < THERMAL_TICKS)
        return;
    th.ticks = 0;
    th.ec *= decay(TH_TAU_CHIP);
    th.ex *= decay(TH_TAU_XTAL);
    th.ee *= decay(TH_EARLY_TAU);
    th.ed *= decay(0.8192f); /* radio_tx_run(): c -= c >> 15 per update at 40 kHz */
    thermal_update();
}

/* ---- ADF4351 ------------------------------------------------------------------------------------------------------- */

/* Registers 5 to 0, in the order they are written: adf_plan() makes them from the settings. */
static uint32_t adf_regs[6];
static struct {
    uint32_t khz;
    uint8_t power, ref;
} adf_planned;
static int adf_unlocked; /* ticks with MUXOUT low; negative after a programming: the second it waits */
static bool adf_pending; /* the receiver stopped to program it */

/* The registers for the settings' LO: the VCO (2.2 .. 4.4 GHz) divided by 1 .. 64, feedback from the VCO, the phase detector
 * at the reference divided to at most 32 MHz; fractional-N with the MOD (2 .. 4095) that comes closest, integer-N when the
 * frequency falls on a multiple of the phase detector's. RF out A only, muted until lock; MUXOUT and the LD pin show the lock. */
COLD(adf_plan) static void adf_plan(void)
{
    uint32_t ref = lo_ref_mhz[settings.lo_ref] * 1000u, r = (ref + 31999u) / 32000u, pfd = ref / r, div = 0; /* kHz */
    while ((settings.lo_khz << div) < 2200000u && div < 6)
        div++;
    uint32_t vco = settings.lo_khz << div, n = vco / pfd, rem = vco % pfd, frac = 0, mod = 2;
    if (rem) {
        float best = 2;
        for (uint32_t m = 2; m < 4096; m++) {
            uint32_t f = (rem * m + pfd / 2) / pfd;
            float e = (float)f / (float)m - (float)rem / (float)pfd;
            e = e < 0 ? -e : e;
            if (f && f < m && e < best) {
                best = e;
                frac = f;
                mod = m;
                if (f * pfd == rem * m) /* exact */
                    break;
            }
        }
    }
    bool integer = frac == 0, p89 = n >= 75; /* the 8/9 prescaler: INT 75 and up; 4/5 (VCO up to 3.6 GHz): 23 and up */
    uint32_t band = (pfd + 124) / 125; /* the band select clock: at most 125 kHz */
    adf_regs[0] = 1u << 22 | 3u << 19 | 5;                                                          /* R5: LD pin: lock */
    adf_regs[1] = 1u << 23 | div << 20 | (band > 255 ? 255 : band) << 12 | 1u << 10 | 1u << 5 |
                  (uint32_t)settings.lo_power << 3 | 4;                                             /* R4 */
    adf_regs[2] = (integer ? 1u << 22 : 0) | 150u << 3 | 3;                                         /* R3: ABP 3 ns in integer-N */
    adf_regs[3] = 6u << 26 | r << 14 | 7u << 9 | (integer ? 3u << 7 : 0) | 1u << 6 | 2; /* R2: MUXOUT lock, 2.5 mA, LDF, LDP */
    adf_regs[4] = (uint32_t)p89 << 27 | 1u << 15 | mod << 3 | 1;                                   /* R1: phase 1 */
    adf_regs[5] = n << 15 | frac << 3;                                                              /* R0 */
    adf_planned.khz = settings.lo_khz;
    adf_planned.power = settings.lo_power;
    adf_planned.ref = settings.lo_ref;
}

/* All six registers, 32 bits each, most significant first; about 0.4 ms. */
COLD(adf_write) static void adf_write(void)
{
    for (unsigned r = 0; r < 6; r++) {
        for (int b = 31; b >= 0; b--) {
            REG(adf_regs[r] >> b & 1 ? GPIO_OUT1_W1TS_REG : GPIO_OUT1_W1TC_REG) = 1u << (ADF_DATA_GPIO - 32);
            delay_us(1);
            REG(GPIO_OUT1_W1TS_REG) = 1u << (ADF_CLK_GPIO - 32);
            delay_us(1);
            REG(GPIO_OUT1_W1TC_REG) = 1u << (ADF_CLK_GPIO - 32);
        }
        delay_us(1);
        REG(GPIO_OUT1_W1TS_REG) = 1u << (ADF_LE_GPIO - 32); /* the register takes the bits */
        delay_us(1);
        REG(GPIO_OUT1_W1TC_REG) = 1u << (ADF_LE_GPIO - 32);
    }
    adf_unlocked = ADF_UNLOCK_TICKS - (int)TICK_HZ;
}

static void input_pin(unsigned gpio);
static void output_pin(unsigned gpio);

/* After a save: written again if the LO changed. */
COLD(adf_update) static void adf_update(void)
{
    if (adf_planned.khz != settings.lo_khz || adf_planned.power != settings.lo_power || adf_planned.ref != settings.lo_ref) {
        adf_plan();
        adf_write();
    }
}

/* Pins, then the registers once the chip is on. */
COLD(adf_init) static void adf_init(void)
{
    input_pin(ADF_MUX_GPIO);
    output_pin(ADF_CLK_GPIO);
    output_pin(ADF_DATA_GPIO);
    output_pin(ADF_LE_GPIO);
    output_pin(ADF_CE_GPIO);
    REG(GPIO_OUT1_W1TS_REG) = 1u << (ADF_CE_GPIO - 32); /* chip enabled */
    delay_us(1000);
    adf_plan();
    adf_write();
}

/* MUXOUT, from `in` (GPIO_IN_REG): true when it is time to program it again. */
static bool adf_lost(uint32_t in)
{
    if (in >> ADF_MUX_GPIO & 1)
        adf_unlocked = 0;
    else if (++adf_unlocked == ADF_UNLOCK_TICKS)
        return true;
    return false;
}

/* ---- main loop ----------------------------------------------------------------------------------------------------- */

static void input_pin(unsigned gpio)
{
    REG(GPIO_ENABLE_W1TC_REG) = 1u << gpio;
    REG(PERIPHS_IO_MUX_GPIO0_U + 4 * gpio) = (PIN_FUNC_GPIO << MCU_SEL_S) | FUN_IE | FUN_PU;
}

static void output_pin(unsigned gpio)
{
    REG(GPIO_FUNC0_OUT_SEL_CFG_REG + 4 * gpio) = SIG_GPIO_OUT_IDX;
    REG(PERIPHS_IO_MUX_GPIO0_U + 4 * gpio) = PIN_FUNC_GPIO << MCU_SEL_S;
    if (gpio < 32) {
        REG(GPIO_OUT_W1TC_REG) = 1u << gpio;
        REG(GPIO_ENABLE_W1TS_REG) = 1u << gpio;
    } else {
        REG(GPIO_OUT1_W1TC_REG) = 1u << (gpio - 32);
        REG(GPIO_ENABLE1_W1TS_REG) = 1u << (gpio - 32);
    }
}

/* One colour to the WS2812 LED(s): 24 bits, green, red, blue, most significant first; a 1 is 0.7 us high, a 0 0.35 us, each
 * bit 1.25 us. About 30 us, so only between receiving and transmitting, never inside the 25 us loop. */
static void led_send(uint32_t grb)
{
    uint32_t t = cpu_cycles();
    for (int i = 23; i >= 0; i--) {
        uint32_t high = (grb >> i & 1) ? CPU_HZ / 1428571u : CPU_HZ / 2857143u;
        while (cpu_cycles() - t < CPU_HZ / 800000u) {
        }
        t = cpu_cycles();
        REG(GPIO_OUT1_W1TS_REG) = LED_GPIOS;
        while (cpu_cycles() - t < high) {
        }
        REG(GPIO_OUT1_W1TC_REG) = LED_GPIOS;
    }
}

/* TR_GPIO and the LED follow what the radio does: the switch goes to TX before the carrier starts and back to RX after it ends. */
static void show_tx(bool tx)
{
    static int shown = -1;
    if (shown == (int)tx)
        return;
    shown = tx;
    REG(tx ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG) = 1u << TR_GPIO;
    if (LED_GPIOS)
        led_send(tx ? (uint32_t)LED_LEVEL << 8 : (uint32_t)LED_LEVEL << 16);
}

/* Gain code of a CW element at `ticks` from its nearest edge: a RAMP_TICKS rise and fall. */
static unsigned cw_gain(unsigned full, uint32_t ticks)
{
    if (ticks >= RAMP_TICKS)
        return full;
    return full + (TX_GAIN_WEAKEST - full) * (RAMP_TICKS - ticks) / RAMP_TICKS;
}

enum state { IDLE, KEYER, TX }; /* IDLE: receiving; KEYER: CW-P from the paddle */

/* CW and CW-P transmit a plain carrier with PTT. */
static bool carrier_mode(void) { return settings.mode == MODE_CW || settings.mode == MODE_CWP; }

/* The receiver's mode: CW-P is received as CW. */
static unsigned rx_mode(void) { return settings.mode == MODE_CWP ? MODE_CW : settings.mode; }

/* ---- receiver ------------------------------------------------------------------------------------------------------ */

static struct button ptt = {.gpio = PTT_GPIO}, dot = {.gpio = DOT_GPIO}, dash = {.gpio = DASH_GPIO};
static bool save_pending;
static uint32_t rx_lo_hz;

/* A paddle contact is closed in CW-P. */
static bool paddle(void) { return settings.mode == MODE_CWP && (dot.down || dash.down); }

/* The frequency to program for `hz`, with XTAL_PPB; float, because it also runs while receiving (no 64-bit helpers there). */
static uint32_t corrected(uint32_t hz) { return hz + (int32_t)((float)hz * (XTAL_PPB * 1e-9f)); }

/* Core 0, between the decimator's blocks, at TICK_HZ: PTT and the panel. Anything the receiver cannot do on the fly stops it. */
static void rx_tick(void)
{
    uint32_t in = REG(GPIO_IN_REG);
    button_poll(&ptt, in, DEBOUNCE_TICKS);
    button_poll(&dot, in, PADDLE_DEBOUNCE_TICKS);
    button_poll(&dash, in, PADDLE_DEBOUNCE_TICKS);
    unsigned ev = panel_tick(in, PANEL_RX);
    panel_meter(rx_level());
    rx_volume(settings.volume);
    /* A confirmed change is saved, and the receiver restarts with it (the mode filter is designed outside a run). */
    bool retune = (ev & PANEL_TUNE) && !(ev & PANEL_SAVE) && !rx_tune((int32_t)(corrected(rx_hz()) - rx_lo_hz), rx_mode());
    save_pending |= (ev & PANEL_SAVE) != 0;
    adf_pending |= adf_lost(in);
    if (ptt.down || paddle() || save_pending || retune || adf_pending) {
#if RX_DEBUG
        rx_debug_why[0] += ptt.down;
        rx_debug_why[1] += paddle();
        rx_debug_why[2] += save_pending;
        rx_debug_why[3] += retune;
#endif
        rx_stop();
    }
}

/* Receives until PTT, a paddle in CW-P, a save or a retune outside the passband; the LO sits
 * RX_LO_OFFSET_HZ below the receive frequency. */
static void receive(void)
{
    uint32_t want = corrected(rx_hz());
    if (!radio_beacon_receive(want - RX_LO_OFFSET_HZ, &rx_lo_hz) || !rx_tune((int32_t)(want - rx_lo_hz), rx_mode())) {
#if RX_DEBUG
        rx_debug_why[4]++;
#endif
        for (unsigned i = 0; i < TICK_HZ / 100; i++) { /* the PLL did not lock: 10 ms of panel and PTT, then again */
            delay_us(TICK_CYCLES / (CPU_HZ / 1000000));
            rx_tick();
        }
        return;
    }
#if RX_DEBUG
    rx_debug_why[6]++;
    unsigned code = rx_run(rx_tick, TICK_HZ);
    if (code)
        rx_debug_why[5] = (uint16_t)code;
#else
    rx_run(rx_tick, TICK_HZ);
#endif
}

void app_main(void)
{
    static const struct settings defaults = {
        .dial_hz = DEFAULT_HZ, .mode = DEFAULT_MODE, .wpm = DEFAULT_WPM, .eq = {EQ_FLAT, EQ_FLAT, EQ_FLAT}, .thermal = 1,
        .volume = VOL_DEFAULT, .lo_khz = DEFAULT_LO_KHZ, .lo_power = DEFAULT_LO_POWER, .lo_ref = DEFAULT_LO_REF};
    platform_init();
    settings_load(&defaults);
    radio_init();
    input_pin(PTT_GPIO);
    input_pin(DOT_GPIO);
    input_pin(DASH_GPIO);
    output_pin(TR_GPIO);
    adf_init();
    for (unsigned g = 32; g < 54; g++)
        if (LED_GPIOS >> (g - 32) & 1)
            output_pin(g);
    panel_init(OLED_SH1106);
    rx_init();
    start_core1(); /* core1_main() in capture.c: core 1's half of every receive run */
    mic_init();
    set_frequency(tx_hz());
    thermal_start();

    enum state state = IDLE;
    unsigned audio_phase = 0, gain_prev = TX_GAIN_WEAKEST, fade = 0;
    uint32_t tx_ticks = 0, retry = 0;
    struct {
        bool mark;           /* sending a dot or a dash (else the gap after it, or waiting) */
        uint8_t last, memo;  /* the last element and one remembered from the other paddle: 1 dot, 2 dash, 0 none */
        uint32_t ticks, length, idle, dot;
    } k = {0};
    uint32_t next = cpu_cycles();
    for (;;) {
        if (state == IDLE) {
            show_tx(false); /* the carrier is off */
            if (save_pending) { /* with the receiver stopped: the flash erase blocks */
                save_pending = false;
                settings_save();
                adf_update();
            }
            if (adf_pending) { /* with the receiver stopped: 0.4 ms would make the capture miss its banks */
                adf_pending = false;
                adf_write();
            }
            if (!ptt.down && !paddle())
                receive();
            if (ptt.down) {
                state = TX;
                tx_ticks = 0;
                fade = 0;
                gated = false;
                gate_quiet = 0;
            } else if (paddle()) {
                state = KEYER;
                k.mark = false;
                k.memo = 0;
                k.ticks = k.length = k.idle = 0;
                k.dot = TICK_HZ * 12u / 10u / settings.wpm; /* PARIS: a dot is 1.2 s / WPM */
            }
            if (state == IDLE)
                continue;
            show_tx(true); /* before the PLL is tuned, so before any carrier */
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
        button_poll(&ptt, in, DEBOUNCE_TICKS);
        button_poll(&dot, in, PADDLE_DEBOUNCE_TICKS);
        button_poll(&dash, in, PADDLE_DEBOUNCE_TICKS);
        if (++audio_phase == AUDIO_DIV) {
            audio_phase = 0;
            audio_sample();
        }
        unsigned ev = panel_tick(in, PANEL_TX);
        panel_meter(0);
        if (ev & PANEL_TUNE)
            set_frequency(tx_hz());
        if (ev & PANEL_SAVE)
            save_pending = true;
        if (adf_lost(in))
            adf_write(); /* a late tick, as after a retune */
        if (!tuned && ++retry >= RETRY_TICKS) {
            retry = 0;
            set_frequency(tx_hz());
        }

        if (ptt.down && state != TX) { /* PTT takes over from the keyer */
            key(false);
            state = TX;
            tx_ticks = 0;
            fade = 0;
            gated = false;
            gate_quiet = 0;
        }

        const unsigned full = TX_GAIN_STRONGEST;
        switch (state) {
        case IDLE: /* receive() at the top of the loop; the settings are saved there */
            break;
        case KEYER: /* iambic A with an element memory: a dot or dash, a one-dot gap, then the next from the paddles */
            thermal_tick();
            if (k.ticks >= k.length) {
                key(false);
                if (k.mark) { /* the gap after the element */
                    k.mark = false;
                    k.ticks = 0;
                    k.length = k.dot;
                } else {
                    uint8_t next = k.memo                     ? k.memo
                                   : dot.down && dash.down    ? (uint8_t)(3 - k.last) /* squeezed: alternate */
                                   : dot.down                 ? 1
                                   : dash.down                ? 2
                                                              : 0;
                    k.memo = 0;
                    if (next) {
                        k.mark = true;
                        k.last = next;
                        k.ticks = k.idle = 0;
                        k.length = (next == 2 ? 3 : 1) * k.dot;
                        if (tuned)
                            key(true);
                    } else if (++k.idle >= 7 * k.dot) { /* a word gap without a paddle: receive */
                        state = IDLE;
                        break;
                    }
                }
            }
            if (k.mark && !k.memo && (k.last == 1 ? dash.down : dot.down))
                k.memo = (uint8_t)(3 - k.last); /* the other paddle during an element: sent after it */
            if (keyed) {
                uint32_t edge = k.ticks < k.length - k.ticks ? k.ticks : k.length - k.ticks;
                emit(cw_gain(full, edge), 0);
            }
            k.ticks++;
            break;
        case TX:
            thermal_tick();
            if (!ptt.down) {
                if (carrier_mode() && keyed && fade < RAMP_TICKS) { /* key up: the falling edge first */
                    emit(cw_gain(full, RAMP_TICKS - ++fade), 0);
                    break;
                }
                key(false);
#if RX_DEBUG
                rx_debug_mark = cpu_cycles();
#endif
                state = IDLE;
                break;
            }
            if (!keyed && tuned && !gated)
                key(true);
            if (!keyed && !gated)
                break;
            tx_ticks++;
            if (carrier_mode()) {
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
                    emit(gain_code(e * e), 0);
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
                    gain_prev = gain_code(z2);
                }
            }
            break;
        }
    }
}
