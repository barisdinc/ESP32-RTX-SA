/*
 * Receiver sample path (rx.h).
 *
 *   capture.c, both cores   16 Msps IQ -> dsp_unit() -> 250 ksps, queued in unit order into `iq`
 *   core 0, stream_pump()   oscillator -> /8 (31.25 ksps) -> /4 (7.8125 ksps) -> mode filter, demodulator, AGC
 *                           -> x2 (15.625 ksps) -> `audio` -> PWM duty at the exact sample times
 *
 *   USB, LSB  Weaver: the oscillator puts the middle of the 300 .. 2700 Hz passband at zero, a +-1.2 kHz low-pass keeps the
 *             sideband, a 1500 Hz oscillator moves it back up (USB) or down (LSB); the real part is the audio
 *   CW        the carrier at zero, +-400 Hz, heard as a 600 Hz tone
 *   AM        envelope, divided by its own average (the carrier): the modulation depth is the volume
 *   FM        frequency discriminator at 31.25 ksps, 3 kHz deviation = 0.5 of full scale
 *
 * stream_pump() runs on core 0 inside capture.c's loops: it must stay short and must not call the ROM (its working memory holds
 * samples during a run). All filters are windowed-sinc low-passes designed at rx_init().
 */
#include "rx.h"

#include "capture.h"
#include "fastmath.h"
#include "platform.h"
#include "settings.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/io_mux_reg.h"
#include "soc/system_reg.h"
#include "spectrum.h"
#include "stream.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "hal/ledc_ll.h"
#pragma GCC diagnostic pop

#define CPU_HZ 240000000u
#define IQ_SIZE 1024u            /* 4 ms at 250 ksps */
#define AUDIO_SIZE 128u          /* 8 ms at 15.625 ksps */
#define AUDIO_PRIME 48u          /* samples queued before the output starts (3 ms) */
#define AUDIO_RATE 15625u
#define AUDIO_CYCLES (CPU_HZ / AUDIO_RATE)
#define PWM_BITS 9               /* 80 MHz / 512 = 156.25 kHz: far from the switching of a class D amplifier (PAM8403), which
                                    * beat with 78 kHz into a whistle */
#define PWM_MID (1u << (PWM_BITS - 1 + 4)) /* the duty register has 4 fraction bits */
#define PWM_SPAN (PWM_MID * 15 / 16)

#define TAPS_A 64   /* 250 -> 31.25 ksps */
#define TAPS_B 64   /* 31.25 -> 7.8125 ksps */
#define TAPS_M 96   /* mode filter at 7.8125 ksps */
#define TAPS_I 32   /* 7.8125 -> 15.625 ksps */
#define SSB_CENTER_HZ 1500.0f
#define SSB_HALF_HZ 1350.0f
#define CW_TONE_HZ 600.0f
#define CW_HALF_HZ 400.0f
#define FM_SCALE (0.5f / 3000.0f * 31250.0f / (2 * FM_PI)) /* radians per sample -> audio, 3 kHz = 0.5 */
#define AGC_TARGET 0.35f
#define AGC_DECAY 0.99971f        /* the gain recovers within about 0.5 s */
#define AGC_FLOOR (AGC_TARGET / 3000.0f) /* at most about 70 dB of gain: the noise of an empty channel stays moderate */

dsp_config stream_cfg = {.r2 = 4, .format = 0, .shift = 0}; /* 250 ksps, int16, full scale +-16384 */
volatile uint32_t stream_abort, stream_slips;
volatile uint32_t dsp_scalar_only; /* dsp.c: 1 selects its plain C paths (esp32-sdr-trx's self-test); always 0 here */

static uint8_t staging[2][DSP_MAX_OUTPUTS * 4] __attribute__((aligned(16)));
static int16_t iq[2 * IQ_SIZE] __attribute__((aligned(16)));
static uint16_t audio[AUDIO_SIZE];

static struct {
    volatile uint32_t iq_head, iq_tail, commit_seq, dropped;
} q;

/* Filter taps and delay lines; the delay lines hold every sample twice, so that the newest N are always contiguous. */
static float taps_a[TAPS_A], taps_b[TAPS_B], taps_m[TAPS_M], taps_i[TAPS_I];
static struct {
    float ai[2 * TAPS_A], aq[2 * TAPS_A];
    float bi[2 * TAPS_B], bq[2 * TAPS_B];
    float mi[2 * TAPS_M], mq[2 * TAPS_M];
    float x[2 * TAPS_I / 2];
    unsigned a, b, m, x_pos, a_phase, b_phase;
} line;

static struct {
    /* settings, written by rx_tune() */
    volatile float step_r, step_i; /* oscillator step: exp(-j 2 pi offset / RX_RATE) */
    volatile float bfo_r, bfo_i;   /* USB, LSB, CW: the shift back up, per 7.8125 ksps sample */
    volatile unsigned mode;
    /* state */
    float osc_r, osc_i, bfo_pr, bfo_pi, prev_r, prev_i;
    float agc, am_mean;
    unsigned audio_head, audio_tail;
    bool playing;
    uint32_t audio_next, tick_next, tick_cycles;
    void (*tick)(void);
} rx;

/* ---- debug output ---------------------------------------------------------------------------------------------------- */

/*
 * RX_DEBUG=1: the USB serial port carries 64-byte packets of 16 little-endian words (tools/rx_debug.py reads them):
 *   IQ      'RXIQ', sequence, then 7 pairs of float I, Q at 31.25 ksps: the station shifted to zero, before the 31.25 ksps filter
 *   audio   'RXAU', sequence, then 28 uint16 PWM duties at 15.625 ksps (PWM_MID silence, PWM_MID +- PWM_SPAN full scale),
 *           read from the output queue itself
 *   status  'RXST', sequence, dial Hz, offset above the LO in Hz, mode, pairs lost, units dropped, slips,
 *           float mean I^2 + Q^2 of the 250 ksps input (full scale 1), samples in that mean, audio samples lost, microseconds
 *           from rx_debug_mark to the start of this run, then the uint16 rx_debug_why[8] (rx.h); every 0.25 s
 *   spectrum 'RXSP', sequence, then spectrum.h's struct spectrum_stats (counts since the start); after each status packet
 */
#if RX_DEBUG
#define DBG_PAIRS 7
#define DBG_AUDIO 28
#define DBG_SIZE 48u /* pairs, 1.5 ms: the work region has no room for more */
#define DBG_STATUS_CYCLES (CPU_HZ / 4)
static float dbg_iq[2 * DBG_SIZE];
uint32_t rx_debug_mark;
uint16_t rx_debug_why[8];
static struct {
    unsigned head, tail, n, audio_tail;
    uint32_t seq, lost, audio_lost, status_last, switch_us;
    int32_t offset;
    float power;
    bool spectrum_due;
} dbg;

static inline void dbg_put(float i, float q)
{
    if (dbg.head - dbg.tail >= DBG_SIZE) {
        dbg.lost++;
        return;
    }
    unsigned at = dbg.head++ % DBG_SIZE;
    dbg_iq[2 * at] = i;
    dbg_iq[2 * at + 1] = q;
}

/* One packet at most, never waits. */
static inline void dbg_send(uint32_t now)
{
    uint32_t p[16];
    if (now - dbg.status_last >= DBG_STATUS_CYCLES) {
        float mean = dbg.n ? dbg.power * recipf((float)dbg.n) : 0;
        p[0] = 0x54535852; /* "RXST" */
        p[1] = dbg.seq;
        p[2] = settings.dial_hz;
        p[3] = (uint32_t)dbg.offset;
        p[4] = rx.mode;
        p[5] = dbg.lost;
        p[6] = q.dropped;
        p[7] = stream_slips;
        __builtin_memcpy(&p[8], &mean, 4);
        p[9] = dbg.n;
        p[10] = dbg.audio_lost;
        p[11] = dbg.switch_us;
        __builtin_memcpy(&p[12], rx_debug_why, 16);
        if (serial_try_write(p, sizeof p)) {
            dbg.seq++;
            dbg.status_last = now;
            dbg.power = 0;
            dbg.n = 0;
            dbg.spectrum_due = true;
        }
        return;
    }
    if (dbg.spectrum_due) {
        p[0] = 0x50535852; /* "RXSP" */
        p[1] = dbg.seq;
        __builtin_memcpy(&p[2], &spectrum_stats, sizeof spectrum_stats);
        for (unsigned k = 2 + sizeof spectrum_stats / 4; k < 16; k++)
            p[k] = 0;
        if (serial_try_write(p, sizeof p)) {
            dbg.seq++;
            dbg.spectrum_due = false;
        }
        return;
    }
    if (rx.audio_head - dbg.audio_tail > AUDIO_SIZE - DBG_AUDIO) { /* the queue overwrote them */
        dbg.audio_lost += rx.audio_head - dbg.audio_tail;
        dbg.audio_tail = rx.audio_head;
    }
    if (rx.audio_head - dbg.audio_tail >= DBG_AUDIO) {
        p[0] = 0x55415852; /* "RXAU" */
        p[1] = dbg.seq;
        uint16_t *a = (uint16_t *)&p[2];
        for (unsigned k = 0; k < DBG_AUDIO; k++)
            a[k] = audio[(dbg.audio_tail + k) % AUDIO_SIZE];
        if (serial_try_write(p, sizeof p)) {
            dbg.seq++;
            dbg.audio_tail += DBG_AUDIO;
        }
        return;
    }
    if (dbg.head - dbg.tail < DBG_PAIRS)
        return;
    p[0] = 0x51495852; /* "RXIQ" */
    p[1] = dbg.seq;
    for (unsigned k = 0; k < DBG_PAIRS; k++) {
        unsigned at = (dbg.tail + k) % DBG_SIZE;
        __builtin_memcpy(&p[2 + 2 * k], &dbg_iq[2 * at], 8);
    }
    if (serial_try_write(p, sizeof p)) {
        dbg.seq++;
        dbg.tail += DBG_PAIRS;
    }
}
#endif

/* ---- filters --------------------------------------------------------------------------------------------------------- */

/* Windowed-sinc (Hamming) low-pass of even length n, cutoff fc in Hz at rate fs, DC gain `gain`. */
static void lowpass(float *h, unsigned n, float fc, float fs, float gain)
{
    float f = fc * recipf(fs), step = 2 * FM_PI * recipf((float)(n - 1)), sum = 0;
    for (unsigned k = 0; k < n; k++) {
        float t = (float)k - (float)(n - 1) * 0.5f; /* n even: never 0 */
        float s = sin_approx(2 * FM_PI * f * t) * recipf(FM_PI * absf(t)) * (t < 0 ? -1 : 1);
        h[k] = s * (0.54f - 0.46f * cos_approx(step * (float)k));
        sum += h[k];
    }
    gain *= recipf(sum);
    for (unsigned k = 0; k < n; k++)
        h[k] *= gain;
}

static inline float dot(const float *h, const float *x, unsigned n)
{
    float a = 0;
    for (unsigned k = 0; k < n; k++)
        a += h[k] * x[k];
    return a;
}

static inline void push(float *d, unsigned n, unsigned *pos, float v)
{
    d[*pos] = d[*pos + n] = v;
    *pos = *pos + 1 == n ? 0 : *pos + 1;
}

static inline void push2(float *di, float *dq, unsigned n, unsigned *pos, float vi, float vq)
{
    di[*pos] = di[*pos + n] = vi;
    dq[*pos] = dq[*pos + n] = vq;
    *pos = *pos + 1 == n ? 0 : *pos + 1;
}

/* ---- audio output ---------------------------------------------------------------------------------------------------- */

static inline void pwm_write(uint32_t duty)
{
    LEDC.channel_group[LEDC_LOW_SPEED_MODE].channel[0].duty.duty = duty;
    LEDC.channel_group[LEDC_LOW_SPEED_MODE].channel[0].conf1.duty_start = 1;
    LEDC.channel_group[LEDC_LOW_SPEED_MODE].channel[0].conf0.low_speed_update = 1;
}

static void pwm_init(void)
{
    REG(SYSTEM_PERIP_CLK_EN0_REG) |= SYSTEM_LEDC_CLK_EN;
    REG(SYSTEM_PERIP_RST_EN0_REG) |= SYSTEM_LEDC_RST;
    REG(SYSTEM_PERIP_RST_EN0_REG) &= ~SYSTEM_LEDC_RST;
    LEDC.conf.clk_en = 1;
    ledc_ll_set_slow_clk_sel(&LEDC, LEDC_SLOW_CLK_APB);
    ledc_ll_set_clock_divider(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_TIMER_0, 256); /* Q8: divide by 1 */
    ledc_ll_set_duty_resolution(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_TIMER_0, PWM_BITS);
    ledc_ll_ls_timer_update(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_TIMER_0);
    ledc_ll_timer_rst(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_TIMER_0);
    ledc_ll_timer_resume(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_TIMER_0);
    ledc_ll_ls_timer_update(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_TIMER_0);
    ledc_ll_bind_channel_timer(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, LEDC_TIMER_0);
    ledc_ll_set_hpoint(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
    ledc_ll_set_duty_direction(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, LEDC_DUTY_DIR_INCREASE);
    ledc_ll_set_duty_num(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1);
    ledc_ll_set_duty_cycle(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1);
    ledc_ll_set_duty_scale(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
    ledc_ll_set_idle_level(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
    ledc_ll_set_sig_out_en(&LEDC, LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, true);
    pwm_write(PWM_MID);

    REG(GPIO_FUNC0_OUT_SEL_CFG_REG + 4 * RX_AUDIO_GPIO) = LEDC_LS_SIG_OUT0_IDX;
    REG(PERIPHS_IO_MUX_GPIO0_U + 4 * RX_AUDIO_GPIO) = (PIN_FUNC_GPIO << MCU_SEL_S) | (2u << FUN_DRV_S);
    REG(GPIO_ENABLE_W1TS_REG) = 1u << RX_AUDIO_GPIO;
}

/* Plays the next queued sample once its time has come; holds the last one when the queue runs dry. */
static inline void audio_out(uint32_t now)
{
    if ((int32_t)(now - rx.audio_next) < 0)
        return;
    rx.audio_next += AUDIO_CYCLES;
    if ((int32_t)(now - rx.audio_next) > (int32_t)(4 * AUDIO_CYCLES))
        rx.audio_next = now + AUDIO_CYCLES; /* after a long stall: do not try to catch up */
    unsigned fill = rx.audio_head - rx.audio_tail;
    if (!rx.playing) {
        if (fill < AUDIO_PRIME)
            return;
        rx.playing = true;
    }
    if (!fill) {
        rx.playing = false; /* starved: wait for AUDIO_PRIME again */
        return;
    }
    pwm_write(audio[rx.audio_tail++ % AUDIO_SIZE]);
}

static float volume = 1; /* rx_volume() */

static inline void audio_put(float x)
{
    x *= volume;
    x = x > 1 ? 1 : x < -1 ? -1 : x;
    if (rx.audio_head - rx.audio_tail >= AUDIO_SIZE)
        return; /* the output is behind: drop */
    audio[rx.audio_head++ % AUDIO_SIZE] = (uint16_t)((int32_t)PWM_MID + (int32_t)(x * (float)PWM_SPAN));
}

/* ---- demodulator ----------------------------------------------------------------------------------------------------- */

/* One audio sample at 7.8125 ksps: AGC (not FM), then twice the rate. */
static void audio_sample(float x, bool agc)
{
    if (agc) {
        float m = absf(x);
        rx.agc = m > rx.agc ? m : rx.agc * AGC_DECAY;
        x *= AGC_TARGET * recipf(rx.agc > AGC_FLOOR ? rx.agc : AGC_FLOOR);
    }
    line.x[line.x_pos] = line.x[line.x_pos + TAPS_I / 2] = x;
    line.x_pos = line.x_pos + 1 == TAPS_I / 2 ? 0 : line.x_pos + 1;
    const float *w = line.x + line.x_pos;
    float y0 = 0, y1 = 0;
    for (unsigned k = 0; k < TAPS_I / 2; k++) { /* polyphase: the even taps, then the odd ones */
        y0 += taps_i[2 * k] * w[TAPS_I / 2 - 1 - k];
        y1 += taps_i[2 * k + 1] * w[TAPS_I / 2 - 1 - k];
    }
    audio_put(y0);
    audio_put(y1);
}

/* One channel sample at 7.8125 ksps (not FM). */
static void channel_sample(float zi, float zq)
{
    unsigned mode = rx.mode;
    if (mode == MODE_AM) {
        float p = zi * zi + zq * zq;
        float a = p > 1e-12f ? p * rsqrtf(p) : 0;
        rx.am_mean += (a - rx.am_mean) * (1.0f / 512);
        float m = rx.am_mean > 1e-5f ? rx.am_mean : 1e-5f;
        audio_sample((a - m) * recipf(m) * 0.5f, false);
        return;
    }
    push2(line.mi, line.mq, TAPS_M, &line.m, zi, zq);
    float yi = dot(taps_m, line.mi + line.m, TAPS_M), yq = dot(taps_m, line.mq + line.m, TAPS_M);
    float br = rx.bfo_pr * rx.bfo_r - rx.bfo_pi * rx.bfo_i;
    float bi = rx.bfo_pr * rx.bfo_i + rx.bfo_pi * rx.bfo_r;
    float g = 1.5f - 0.5f * (br * br + bi * bi); /* keeps the oscillator on the unit circle */
    rx.bfo_pr = br * g;
    rx.bfo_pi = bi * g;
    audio_sample(yi * rx.bfo_pr - yq * rx.bfo_pi, true);
}

/* One sample at 31.25 ksps. */
static void wide_sample(float yi, float yq)
{
#if RX_DEBUG
    dbg_put(yi, yq);
#endif
    if (rx.mode == MODE_FM) {
        float d = atan2_approx(yq * rx.prev_r - yi * rx.prev_i, yi * rx.prev_r + yq * rx.prev_i);
        rx.prev_r = yi;
        rx.prev_i = yq;
        push(line.bi, TAPS_B, &line.b, d * FM_SCALE);
        if (++line.b_phase == 4) {
            line.b_phase = 0;
            audio_sample(dot(taps_b, line.bi + line.b, TAPS_B), false);
        }
        return;
    }
    push2(line.bi, line.bq, TAPS_B, &line.b, yi, yq);
    if (++line.b_phase == 4) {
        line.b_phase = 0;
        channel_sample(dot(taps_b, line.bi + line.b, TAPS_B), dot(taps_b, line.bq + line.b, TAPS_B));
    }
}

/* Eight samples at 250 ksps: oscillator, then one sample at 31.25 ksps. */
static void demodulate8(const int16_t *s)
{
    float or_ = rx.osc_r, oi = rx.osc_i, sr = rx.step_r, si = rx.step_i;
    for (unsigned n = 0; n < 8; n++) {
        float xi = (float)s[2 * n] * (1.0f / 16384), xq = -(float)s[2 * n + 1] * (1.0f / 16384); /* conjugated: the radio delivers LO - RF */
        float mi = xi * or_ - xq * oi, mq = xi * oi + xq * or_;
#if RX_DEBUG
        dbg.power += xi * xi + xq * xq;
        dbg.n++;
#endif
        push2(line.ai, line.aq, TAPS_A, &line.a, mi, mq);
        float t = or_ * sr - oi * si;
        oi = or_ * si + oi * sr;
        or_ = t;
    }
    float g = 1.5f - 0.5f * (or_ * or_ + oi * oi);
    rx.osc_r = or_ * g;
    rx.osc_i = oi * g;
    wide_sample(dot(taps_a, line.ai + line.a, TAPS_A), dot(taps_a, line.aq + line.a, TAPS_A));
}

/* ---- capture.c interface --------------------------------------------------------------------------------------------- */

void stream_begin(void)
{
    q.iq_head = q.iq_tail = 0;
    q.commit_seq = 0;
    q.dropped = 0;
    stream_abort = 0;
    stream_slips = 0;
    memory_barrier();
}

static inline __attribute__((always_inline)) void unit_body(const unsigned core1, uint32_t sequence, const uint32_t *cur,
                                                            const uint32_t *prev, unsigned first, unsigned count,
                                                            uint32_t start)
{
    uint8_t *buf = staging[core1];
    unsigned n = (core1 ? dsp_unit_core1 : dsp_unit)(&stream_cfg, cur, prev, first, count, start, sequence != 0, buf,
                                                     core1 ? 0 : stream_pump);
    /* Samples enter the queue in unit order. */
    while (q.commit_seq != sequence && !stream_abort) {
        if (!core1)
            stream_pump();
        else
            spectrum_step(iq, IQ_SIZE, q.iq_head);
    }
    if (stream_abort)
        return;
    uint32_t head = q.iq_head;
    if (IQ_SIZE - (head - q.iq_tail) >= n) {
        const uint32_t *s = (const uint32_t *)buf;
        uint32_t *d = (uint32_t *)iq;
        for (unsigned i = 0; i < n; i++)
            d[(head + i) & (IQ_SIZE - 1)] = s[i];
        memory_barrier();
        q.iq_head = head + n;
    } else {
        q.dropped++;
    }
    memory_barrier();
    q.commit_seq = sequence + 1;
}

void stream_unit(uint32_t sequence, const uint32_t *cur, const uint32_t *prev, unsigned first, unsigned count,
                 uint32_t start, uint32_t out_start)
{
    (void)out_start;
    unit_body(0, sequence, cur, prev, first, count, start);
}

void CORE1_CODE stream_unit_core1(uint32_t sequence, const uint32_t *cur, const uint32_t *prev, unsigned first,
                                  unsigned count, uint32_t start, uint32_t out_start)
{
    (void)out_start;
    unit_body(1, sequence, cur, prev, first, count, start);
}

void stream_pump(void)
{
    uint32_t now = cpu_cycles();
    audio_out(now);
#if RX_DEBUG
    dbg_send(now);
#endif
    if ((int32_t)(now - rx.tick_next) >= 0) {
        rx.tick_next += rx.tick_cycles;
        if ((int32_t)(now - rx.tick_next) > (int32_t)(10 * rx.tick_cycles))
            rx.tick_next = now + rx.tick_cycles;
        rx.tick();
    }
    uint32_t tail = q.iq_tail;
    if (q.iq_head - tail >= 8 && rx.audio_head - rx.audio_tail <= AUDIO_SIZE - 2) {
        unsigned at = tail & (IQ_SIZE - 1); /* 8 samples never wrap: IQ_SIZE is a multiple of 8 */
        demodulate8(iq + 2 * at);
        memory_barrier();
        q.iq_tail = tail + 8;
    }
}

void CORE1_CODE stream_pump_core1(void) { spectrum_step(iq, IQ_SIZE, q.iq_head); }

void stream_finish(void) { pwm_write(PWM_MID); }

/* ---- rx.h ------------------------------------------------------------------------------------------------------------ */

COLD(rx_init) void rx_init(void)
{
    lowpass(taps_a, TAPS_A, 15000, RX_RATE, 1);
    lowpass(taps_b, TAPS_B, 3600, RX_RATE / 8.0f, 1);
    lowpass(taps_i, TAPS_I, 3900, AUDIO_RATE, 2);
    rx.mode = ~0u; /* the first rx_tune() designs the mode filter */
    spectrum_init();
    pwm_init();
}

bool rx_tune(int32_t offset_hz, unsigned mode)
{
    if (offset_hz < RX_MIN_OFFSET_HZ || offset_hz > RX_MAX_OFFSET_HZ)
        return false;
    float center = mode == MODE_USB ? SSB_CENTER_HZ : mode == MODE_LSB ? -SSB_CENTER_HZ : 0;
    float bfo = mode == MODE_CW ? CW_TONE_HZ : center;
    float w = -2 * FM_PI * ((float)offset_hz + center) * (1.0f / RX_RATE);
#if RX_DEBUG
    dbg.offset = offset_hz;
#endif
    rx.step_r = cos_approx(w);
    rx.step_i = sin_approx(w);
    spectrum_tune(offset_hz);
    if (mode != rx.mode) {
        float b = 2 * FM_PI * bfo * (32.0f / RX_RATE);
        rx.bfo_r = cos_approx(b);
        rx.bfo_i = sin_approx(b);
        lowpass(taps_m, TAPS_M, mode == MODE_CW ? CW_HALF_HZ : SSB_HALF_HZ, RX_RATE / 32.0f, 1);
        rx.mode = mode;
    }
    return true;
}

unsigned rx_run(void (*tick)(void), uint32_t tick_hz)
{
    uint32_t now = cpu_cycles();
#if RX_DEBUG
    dbg.switch_us = (now - rx_debug_mark) / (CPU_HZ / 1000000);
#endif
    rx.tick = tick;
    rx.tick_cycles = CPU_HZ / tick_hz;
    rx.tick_next = now;
    rx.audio_next = now;
    rx.audio_head = rx.audio_tail = 0;
#if RX_DEBUG
    dbg.audio_tail = 0;
#endif
    rx.playing = false;
    rx.osc_r = rx.bfo_pr = rx.prev_r = 1;
    rx.osc_i = rx.bfo_pi = rx.prev_i = 0;
    rx.agc = AGC_FLOOR;
    rx.am_mean = 0;
    float *f = (float *)&line;
    for (unsigned i = 0; i < sizeof(line) / sizeof(float); i++)
        f[i] = 0;
    return capture_run(0);
}

void rx_stop(void) { capture_stop = 1; }

float rx_level(void) { return rx.agc; }

void rx_volume(unsigned step)
{
    static unsigned now = VOL_DEFAULT;
    if (step == now)
        return;
    now = step;
    float g = 0; /* 0: off */
    if (step) {
        g = 1;
        for (unsigned i = step; i < VOL_DEFAULT; i++)
            g *= 0.7943282f; /* -2 dB */
        for (unsigned i = VOL_DEFAULT; i < step; i++)
            g *= 1.2589254f; /* +2 dB */
    }
    volume = g;
}
