/* The spectrum around the dial (see spectrum.h). */
#include "spectrum.h"

#include "fastmath.h"
#include "platform.h"

#define N 256u          /* FFT points */
#define LOG_N 8u
#define HB_DEPTH 32u    /* a half-band stage's delay line: its 27 taps, a power of 2 */
#define HB_MAX 5u       /* stages at most: /32 */
#define INGEST 8u       /* queue pairs a step */
#define FLY 32u         /* butterflies a step */
#define BINS 32u        /* bins a step (power) */
#define LEVELS 30u      /* levels a step (the line) */
#define RANGE 12.0f     /* log2 units of power (3 dB each) from the bottom of the scale to the top: 36 dB */
#define BELOW 0.5f      /* the noise floor sits this far above the bottom: weak signals stand out */

/* Half-band low-pass, 27 taps (remez, pass 0 .. 0.2, stop 0.3 .. 0.5 of the input rate: 51 dB): the centre and the odd taps
 * either side of it; every other tap is 0. */
#define HB_C 0.49868f
static const float hb_taps[7] = {0.31453574f, -0.09729570f, 0.05007257f, -0.02813616f, 0.01551844f, -0.00788966f, 0.00385431f};

const uint8_t spectrum_khz[SPEC_SPANS] = {5, 10, 25, 50};
static const uint8_t stages[SPEC_SPANS] = {5, 4, 3, 2};     /* 7.8125, 15.625, 31.25, 62.5 ksps */
static const uint8_t min_blocks[SPEC_SPANS] = {2, 3, 6, 12}; /* at most about 15 .. 20 lines a second */
/* FFT bins a pixel: the span over the output rate, times N / SPEC_LINE (5 / 7.8125 = 10 / 15.625 = 0.64, 25 / 31.25 = 0.8) */
static const float bins_px[SPEC_SPANS] = {0.64f * N / SPEC_LINE, 0.64f * N / SPEC_LINE, 0.8f * N / SPEC_LINE, 0.8f * N / SPEC_LINE};

/* The large buffers: outside the work region (memory.ld: spec, the free end of the start-up code's bank), never zeroed by the
 * start-up code. Core 1 alone uses them, but for the lines. */
static struct {
    float x[2 * N];              /* the block, in bit-reversed order, then its transform */
    float acc[N];                /* power, summed over `blocks` blocks */
    float hb[HB_MAX][2 * HB_DEPTH];
    float sinq[N / 4 + 1];       /* sin(2 pi k / N), k 0 .. N / 4 */
    uint8_t line[2][SPEC_LINE];
} sp __attribute__((section(".spec_bss"), aligned(16)));

/* Shared: written by core 0 ... */
static volatile struct {
    float step_r, step_i;  /* the oscillator's step: exp(-j 2 pi offset / 250 kHz) */
    uint32_t gen;          /* changed after span or step: core 1 starts again */
    uint8_t span, on, level;
    uint8_t held;          /* the line core 0 shows: index + 1, 0 none */
    uint8_t ready;         /* ... and by core 1: a line for core 0, index + 1, 0 none (core 0 clears it) */
} sh;

/* ... and core 1's own state. */
enum { COLLECT, FFT, POWER, LINE };
static struct {
    uint32_t gen, tail;
    unsigned state, n, nst, blocks, k, stage, w;
    unsigned hb_pos[HB_MAX], hb_odd[HB_MAX];
    float osc_r, osc_i, step_r, step_i, floor, sum, scale, bins_px;
    bool floor_ok;
} c1;

#if RX_DEBUG
struct spectrum_stats spectrum_stats;
#endif

/* ---- core 0 ------------------------------------------------------------------------------------------------------- */

COLD(spectrum_init) void spectrum_init(void)
{
    for (unsigned k = 0; k <= N / 4; k++)
        sp.sinq[k] = sin_approx(2 * FM_PI * (float)k * (1.0f / N));
    sh.step_r = 1;
    sh.step_i = 0;
    sh.level = SPEC_LEVEL_DEFAULT;
}

void spectrum_tune(int32_t offset_hz)
{
    float w = -2 * FM_PI * (float)offset_hz * (1.0f / 250000);
    sh.step_r = cos_approx(w);
    sh.step_i = sin_approx(w);
    memory_barrier();
    sh.gen++;
}

void spectrum_level(unsigned level) { sh.level = (uint8_t)(level < 1 ? 1 : level > SPEC_LEVEL_MAX ? SPEC_LEVEL_MAX : level); }

void spectrum_span(unsigned span)
{
    sh.span = (uint8_t)(span < SPEC_SPANS ? span : SPEC_SPANS - 1);
    sh.on = 1;
    memory_barrier();
    sh.gen++;
}

const uint8_t *spectrum_line(void)
{
    unsigned r = sh.ready;
    if (!r || sh.held)
        return 0;
    sh.held = (uint8_t)r;
    memory_barrier();
    sh.ready = 0;
    return sp.line[r - 1];
}

void spectrum_done(void)
{
    memory_barrier();
    sh.held = 0;
}

/* ---- core 1 ------------------------------------------------------------------------------------------------------- */

/* cos and sin of 2 pi k / N, k 0 .. N - 1. */
static inline __attribute__((always_inline)) void cs(unsigned k, float *c, float *s)
{
    unsigned q = k / (N / 4), r = k % (N / 4);
    float a = sp.sinq[r], b = sp.sinq[N / 4 - r];
    switch (q) {
    case 0: *c = b, *s = a; break;
    case 1: *c = -a, *s = b; break;
    case 2: *c = -b, *s = -a; break;
    default: *c = a, *s = -b; break;
    }
}

static inline __attribute__((always_inline)) unsigned reverse8(unsigned v)
{
    v = (v & 0xF0u) >> 4 | (v & 0x0Fu) << 4;
    v = (v & 0xCCu) >> 2 | (v & 0x33u) << 2;
    return (v & 0xAAu) >> 1 | (v & 0x55u) << 1;
}

/* log2(x) for x > 0, within 0.005. */
static inline __attribute__((always_inline)) float log2_approx(float x)
{
    union {
        float f;
        uint32_t u;
    } v = {.f = x};
    float e = (float)((int)(v.u >> 23 & 255) - 127);
    v.u = (v.u & 0x7FFFFFu) | 0x3F800000u;
    return e + (-0.34484843f * v.f + 2.02466578f) * v.f - 0.67487759f;
}

static void CORE1_CODE restart(void)
{
    c1.gen = sh.gen;
    memory_barrier();
    unsigned span = sh.span;
    c1.nst = stages[span];
    c1.bins_px = bins_px[span];
    c1.step_r = sh.step_r;
    c1.step_i = sh.step_i;
    c1.osc_r = 1;
    c1.osc_i = 0;
    for (unsigned s = 0; s < HB_MAX; s++) {
        c1.hb_pos[s] = c1.hb_odd[s] = 0;
        for (unsigned i = 0; i < 2 * HB_DEPTH; i++)
            sp.hb[s][i] = 0;
    }
    c1.state = COLLECT;
    c1.n = c1.blocks = 0;
    c1.floor_ok = false;
}

/* A sample of the last stage's output: into the block while one is being collected. */
static inline __attribute__((always_inline)) void collect(float r, float i)
{
    if (c1.state != COLLECT)
        return;
    float c, s;
    cs(c1.n, &c, &s);
    float w = 0.5f - 0.5f * c; /* Hann */
    unsigned at = 2 * reverse8(c1.n);
    sp.x[at] = r * w;
    sp.x[at + 1] = i * w;
    if (++c1.n == N) {
        c1.state = FFT;
        c1.stage = 1;
        c1.k = 0;
    }
}

/* INGEST pairs from the queue: the oscillator, the half-band stages. */
static void CORE1_CODE ingest(const int16_t *p)
{
    float or_ = c1.osc_r, oi = c1.osc_i, sr = c1.step_r, si = c1.step_i;
    for (unsigned k = 0; k < INGEST; k++) {
        float xr = p[2 * k], xi = -(float)p[2 * k + 1]; /* conjugated, as rx.c: the radio delivers LO - RF */
        float r = xr * or_ - xi * oi, i = xr * oi + xi * or_;
        float t = or_ * sr - oi * si;
        oi = or_ * si + oi * sr;
        or_ = t;
        unsigned s = 0;
        for (; s < c1.nst; s++) {
            float *b = sp.hb[s];
            unsigned pos = c1.hb_pos[s];
            b[2 * pos] = r;
            b[2 * pos + 1] = i;
            c1.hb_pos[s] = (pos + 1) & (HB_DEPTH - 1);
            if ((c1.hb_odd[s] ^= 1))
                break; /* an output every other input */
            unsigned m = (pos - 13) & (HB_DEPTH - 1);
            r = HB_C * b[2 * m];
            i = HB_C * b[2 * m + 1];
            for (unsigned j = 0; j < 7; j++) {
                unsigned a = (pos - 12 + 2 * j) & (HB_DEPTH - 1), z = (pos - 14 - 2 * j) & (HB_DEPTH - 1);
                r += hb_taps[j] * (b[2 * a] + b[2 * z]);
                i += hb_taps[j] * (b[2 * a + 1] + b[2 * z + 1]);
            }
        }
        if (s == c1.nst)
            collect(r, i);
    }
    float g = 1.5f - 0.5f * (or_ * or_ + oi * oi); /* keep |osc| at 1 */
    c1.osc_r = or_ * g;
    c1.osc_i = oi * g;
}

/* FLY butterflies of the radix-2 transform (decimation in time, the input bit-reversed). */
static void CORE1_CODE butterflies(void)
{
    unsigned half = 1u << (c1.stage - 1), tstep = N >> c1.stage;
    for (unsigned b = c1.k; b < c1.k + FLY; b++) {
        unsigned j = b & (half - 1), i0 = ((b >> (c1.stage - 1)) << c1.stage) + j, i1 = i0 + half;
        float c, s;
        cs(j * tstep, &c, &s); /* w = c - j s */
        float *x0 = &sp.x[2 * i0], *x1 = &sp.x[2 * i1];
        float tr = x1[0] * c + x1[1] * s, ti = x1[1] * c - x1[0] * s;
        x1[0] = x0[0] - tr;
        x1[1] = x0[1] - ti;
        x0[0] += tr;
        x0[1] += ti;
    }
    c1.k += FLY;
    if (c1.k == N / 2) {
        c1.k = 0;
        if (++c1.stage > LOG_N)
            c1.state = POWER;
    }
}

static void CORE1_CODE power(void)
{
    for (unsigned b = c1.k; b < c1.k + BINS; b++) {
        float p = sp.x[2 * b] * sp.x[2 * b] + sp.x[2 * b + 1] * sp.x[2 * b + 1];
        sp.acc[b] = c1.blocks ? sp.acc[b] + p : p;
    }
    c1.k += BINS;
    if (c1.k < N)
        return;
    c1.k = 0;
    c1.n = 0;
    c1.state = COLLECT;
#if RX_DEBUG
    spectrum_stats.blocks++;
#endif
    if (++c1.blocks >= min_blocks[sh.span] && !sh.ready) { /* the screen is ready for a line */
        c1.state = LINE;
        c1.w = sh.held == 1 ? 1 : 0;
        c1.sum = 0;
        c1.scale = recipf((float)c1.blocks);
    }
}

/* LEVELS levels of the line, then hands it to core 0. */
static void CORE1_CODE line(void)
{
    uint8_t *out = sp.line[c1.w];
    float lo = c1.floor_ok ? c1.floor - BELOW - ((float)sh.level - SPEC_LEVEL_DEFAULT) : 0, k = 255.0f / RANGE;
    for (unsigned px = c1.k; px < c1.k + LEVELS; px++) {
        float f = ((float)px - (float)SPEC_LINE / 2 + 0.5f) * c1.bins_px + (float)N + 0.5f;
        float l = log2_approx(sp.acc[(unsigned)(int)f & (N - 1)] * c1.scale + 1e-6f);
        c1.sum += l;
        float v = (l - lo) * k;
        out[px] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : (int)v);
    }
    c1.k += LEVELS;
    if (c1.k < SPEC_LINE)
        return;
    float mean = c1.sum * (1.0f / SPEC_LINE);
    bool show = c1.floor_ok; /* the first line after a start only finds the floor: drawn without it, it would be all white */
    c1.floor = c1.floor_ok ? c1.floor + 0.2f * (mean - c1.floor) : mean;
    c1.floor_ok = true;
    c1.k = 0;
    c1.blocks = 0;
    c1.state = COLLECT;
    c1.n = 0;
    if (!show)
        return;
    memory_barrier();
    sh.ready = (uint8_t)(c1.w + 1);
#if RX_DEBUG
    spectrum_stats.lines++;
#endif
}

void CORE1_CODE spectrum_step(const int16_t *iq, unsigned size, uint32_t head)
{
    if (!sh.on)
        return;
#if RX_DEBUG
    uint32_t t0 = cpu_cycles();
#endif
    if (c1.gen != sh.gen) {
        restart();
        c1.tail = head;
    } else if (head - c1.tail > size / 2 - INGEST) {
        /* Behind, or a new run (the queue starts again at 0). The queue's writer waits only for the demodulator, a unit (about
         * 240 pairs) at a time: pairs more than half the queue behind its head may already be overwritten. */
        c1.tail = head;
        if (c1.state == COLLECT)
            c1.n = 0;
#if RX_DEBUG
        spectrum_stats.resyncs++;
#endif
    } else if (head - c1.tail >= INGEST) {
        ingest(iq + 2 * (c1.tail & (size - 1))); /* INGEST pairs never wrap: size is a multiple of it */
        c1.tail += INGEST;
    } else if (c1.state == FFT) {
        butterflies();
    } else if (c1.state == POWER) {
        power();
    } else if (c1.state == LINE) {
        line();
    }
#if RX_DEBUG
    uint32_t t = cpu_cycles() - t0;
    spectrum_stats.steps++;
    if (t > spectrum_stats.max_cycles)
        spectrum_stats.max_cycles = t;
#endif
}
