/*
 * A receiver screen in the style of a desk transceiver, on a simulated band:
 *
 *   +-------------------+---------------------+   0
 *   |  lamp-lit S-meter | VFO A, mode, S read |
 *   |  with a needle    | frequency           |
 *   |                   | RIT / XIT           |
 *   +-------------------+---------------------+ 106
 *   | CW decoder: the text of the CW QSO      |
 *   +-----------------------------------------+ 120
 *   | spectrum, 48 kHz around the dial        |
 *   +-----------------------------------------+ 164 frequency scale
 *   | waterfall                               | 174 .. 239
 *   +-----------------------------------------+
 *
 * The band: SSB QSOs taking turns (one on the dial), a CW station calling CQ, a beacon with slow fading, a group of FT8-like
 * tones in 15 s slots and a noise floor. After 15 s the operator tunes to 10489.508 in CW, where TA7W's CQ is answered by
 * OH2UDS and they exchange reports (the decoder line shows what is keyed after tuning in), listens 15 s, decodes the beacon on
 * 10489.500 (HI HI QO-100 K), watches FT8 on 10489.540 for 30 s and goes back to SSB, QSO to QSO, and again. Colours are kept dim (night mode).
 */
#include "radio_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- layout ------------------------------------------------------------------------------------------------------- */

#define MW 162 /* meter */
#define MH 106
#define PX 162 /* right panel */
#define DEC_Y 106 /* CW decoder line */
#define DEC_H 14
#define SPEC_Y 120
#define SPEC_H 44
#define SCALE_Y 164
#define WF_Y 174
#define WF_H 66
#define BINS 320
#define BIN_HZ 150.0f
#define DB_TOP -50.0f
#define DB_BOTTOM -135.0f

/* ---- random ------------------------------------------------------------------------------------------------------- */

static uint32_t seed = 0x12345678;
static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}
static float frand(void) { return (rnd() >> 8) * (1.0f / 16777216.0f); }
static float frange(float a, float b) { return a + (b - a) * frand(); }

/* ---- the band ----------------------------------------------------------------------------------------------------- */

enum kind { SSB, CW, BEACON, DIGI, CWX, CWB }; /* CWX: other CW stations, keyed at random; CWB: the CW beacon */

typedef struct {
    float env, target, hold; /* speech: level now, the syllable's level, time left of it */
    float formant[3], fdrift[3];
} voice_t;

typedef struct {
    enum kind kind;
    double hz;          /* SSB: suppressed carrier (USB above it); CW, beacon, digital: the tone */
    float db[2];        /* the two stations of a QSO (one for the others) */
    float turn;         /* time left of this turn */
    int who;            /* who talks */
    voice_t v;
    float phase;        /* beacon fading, CW position */
} sig_t;

static sig_t sig[12];
static int nsig;

/* CW: who sends what, and how fast. */
typedef struct {
    uint8_t who, wpm; /* who: 0 TA7W, 1 OH2UDS, 2 the beacon */
    const char *text;
} msg_t;

static const msg_t script[] = {
    {0, 22, "CQ CQ CQ DE TA7W TA7W TA7W K"},
    {1, 20, "TA7W DE OH2UDS OH2UDS K"},
    {0, 22, "OH2UDS DE TA7W GM TNX FER CALL UR RST 599 599 HW? OH2UDS DE TA7W K"},
    {1, 20, "TA7W DE OH2UDS R TNX RPT UR RST 579 579 BK"},
    {0, 22, "R TNX 73 GL OH2UDS DE TA7W SK"},
    {1, 20, "TU 73 E E"},
};
static const msg_t beacon_text[] = {{2, 18, "HI HI QO-100 K"}};
#define SCRIPT_N (int)(sizeof(script) / sizeof(script[0]))
#define MSG_GAP 1.8f
#define QSO_T0 16.0f /* the QSO starts as the operator arrives */

static float t_now;

#define DEC_N 64
static char dec_text[DEC_N];
static uint8_t dec_who[DEC_N];
static int dec_len;
static int cw_who = -1, beacon_key; /* the QSO station keying now (or -1); the beacon's key */

static const char *morse(char c)
{
    static const char *code[] = {".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--", "-.",
                                 "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--.."};
    static const char *digits[] = {"-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----."};
    if (c >= 'A' && c <= 'Z') return code[c - 'A'];
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c == '?') return "..--..";
    if (c == '-') return "-....-";
    return NULL;
}

/* Length of a character in dits, with the gap after it (a space: the rest of a word gap). */
static int char_units(char c)
{
    const char *m = morse(c);
    if (!m) return 4;
    int u = 0;
    for (; *m; m++) u += (*m == '.' ? 1 : 3) + 1;
    return u + 2;
}

static void dec_put(char c, int who)
{
    if (dec_len == DEC_N) {
        memmove(dec_text, dec_text + 1, DEC_N - 1);
        memmove(dec_who, dec_who + 1, DEC_N - 1);
        dec_len--;
    }
    dec_text[dec_len] = c;
    dec_who[dec_len++] = (uint8_t)who;
}

static float msgs_length(const msg_t *m, int n, float tail)
{
    float total = tail;
    for (int i = 0; i < n; i++) {
        float dit = 1.2f / m[i].wpm;
        for (const char *p = m[i].text; *p; p++) total += char_units(*p) * dit;
        total += MSG_GAP;
    }
    return total;
}

/* Messages m[0 .. n-1] then `tail` s of silence, repeating, at time t (s) from their start: returns who keys now (-1: nobody).
 * With decode, the characters finished since time `since` (same clock) go to dec_*. */
static int msgs_eval(const msg_t *m, int n, float tail, float t, int decode, float since)
{
    if (t < 0) return -1;
    float total = msgs_length(m, n, tail), base = floorf(t / total) * total, at = base;
    if (decode) {
        dec_len = 0;
        if (since < base) at = base - total; /* the end of the previous round may still be on the line */
        if (at < 0) at = 0;
    }
    for (;;) {
        for (int i = 0; i < n; i++) {
            float dit = 1.2f / m[i].wpm;
            for (const char *p = m[i].text; *p; p++) {
                float dur = char_units(*p) * dit;
                if (t < at + dur) {
                    float u = (t - at) / dit;
                    for (const char *e = morse(*p); e && *e; e++) {
                        int len = *e == '.' ? 1 : 3;
                        if (u < len) return m[i].who;
                        u -= len + 1;
                        if (u < 0) break;
                    }
                    return -1;
                }
                at += dur;
                if (decode && at >= since) dec_put(*p, m[i].who);
            }
            if (decode && at >= since) {
                dec_put(' ', m[i].who);
                dec_put(' ', m[i].who);
            }
            at += MSG_GAP;
            if (t < at) return -1;
        }
        at += tail;
        if (t < at) return -1;
    }
}

static void voice_init(voice_t *v)
{
    v->env = 0;
    v->target = 0;
    v->hold = 0;
    v->formant[0] = frange(450, 800);
    v->formant[1] = frange(1100, 1700);
    v->formant[2] = frange(2000, 2500);
}

/* Speech: syllables of 80 .. 250 ms, pauses between words and to breathe. */
static void voice_step(voice_t *v, float dt, int talking)
{
    v->hold -= dt;
    if (v->hold <= 0) {
        if (!talking) {
            v->target = 0;
            v->hold = 0.1f;
        } else if (frand() < 0.16f) {
            v->target = 0;
            v->hold = frange(0.15f, 0.7f);
        } else {
            v->target = frange(0.35f, 1.0f);
            v->hold = frange(0.08f, 0.25f);
            for (int i = 0; i < 3; i++)
                v->fdrift[i] = frange(-1, 1);
        }
    }
    float k = v->target > v->env ? 1 - expf(-dt / 0.02f) : 1 - expf(-dt / 0.07f);
    v->env += (v->target - v->env) * k;
    static const float lo[3] = {350, 900, 1800}, hi[3] = {950, 1900, 2650};
    for (int i = 0; i < 3; i++) {
        v->formant[i] += v->fdrift[i] * 900 * dt;
        if (v->formant[i] < lo[i] || v->formant[i] > hi[i]) {
            v->fdrift[i] = -v->fdrift[i];
            v->formant[i] = fminf(fmaxf(v->formant[i], lo[i]), hi[i]);
        }
    }
}

static void add_ssb(double hz, float db_a, float db_b)
{
    sig_t *s = &sig[nsig++];
    memset(s, 0, sizeof(*s));
    s->kind = SSB;
    s->hz = hz;
    s->db[0] = db_a;
    s->db[1] = db_b;
    s->turn = frange(3, 9);
    s->who = rnd() & 1;
    voice_init(&s->v);
}

static void band_init(void)
{
    nsig = 0;
    add_ssb(10489777000.0, -63, -80);  /* on the dial: S9+10 and S6 */
    add_ssb(10489786300.0, -70, -88);  /* S9 and S5 */
    add_ssb(10489763400.0, -84, -77);  /* S6 and S7 */
    add_ssb(10489795700.0, -98, -98);  /* weak, one way */
    sig_t *s = &sig[nsig++];
    memset(s, 0, sizeof(*s));
    s->kind = CW;
    s->hz = 10489508000.0; /* the QSO */
    s->db[0] = -71; /* TA7W, S9 */
    s->db[1] = -83; /* OH2UDS, S7, 90 Hz higher */
    s = &sig[nsig++];
    memset(s, 0, sizeof(*s));
    s->kind = BEACON;
    s->hz = 10489798050.0;
    s->db[0] = -90;
    for (int k = 0; k < 2; k++) {
        s = &sig[nsig++];
        memset(s, 0, sizeof(*s));
        s->kind = CWX;
        s->hz = k ? 10489521700.0 : 10489514300.0;
        s->db[0] = k ? -97 : -88;
        s->phase = k ? 0.06f : 0.05f; /* dit length */
    }
    s = &sig[nsig++];
    memset(s, 0, sizeof(*s));
    s->kind = DIGI;
    s->hz = 10489540200.0; /* FT8: dial 10489.540, tones 200 .. 2700 Hz above it */
    s = &sig[nsig++];
    memset(s, 0, sizeof(*s));
    s->kind = CWB;
    s->hz = 10489500000.0; /* the CW beacon */
    s->db[0] = -78;
    s->db[0] = -100;
}

static void band_step(float dt)
{
    t_now += dt;
    for (int i = 0; i < nsig; i++) {
        sig_t *s = &sig[i];
        if (s->kind != SSB)
            continue;
        s->turn -= dt;
        int talking = s->turn > 0.6f; /* a short gap at the end of a turn */
        if (s->turn <= 0) {
            s->who ^= 1;
            s->turn = frange(4, 11);
        }
        voice_step(&s->v, dt, talking);
    }
}

/* ---- spectrum of the band ----------------------------------------------------------------------------------------- */

static double dial = 10489777000.0, dial_target = 10489777000.0;
static float rit_hz = 0;
static int mode_cw;  /* 0 USB, 1 CW */
static int phase = 0; /* the operator: 0 SSB, 1 the CW QSO, 2 the CW beacon, 3 FT8 */
#define CW_PITCH 600.0f
static float spec_avg[BINS], spec_now[BINS];

static inline float gauss(float x, float w) { return expf(-x * x / (2 * w * w)); }
static inline float db2p(float db) { return powf(10.0f, db * 0.1f); }

/* The power (mW) of the band in each bin, and in the receive passband. */
static float band_spectrum(float *p)
{
    double left = dial - BINS / 2 * BIN_HZ;
    for (int b = 0; b < BINS; b++) {
        float u = frand() + 1e-6f;
        p[b] = db2p(-129) * -logf(u); /* noise: exponentially distributed power */
    }
    float pass = 0;
    double pass_lo = dial + rit_hz + (mode_cw ? CW_PITCH - 250 : 300), pass_hi = dial + rit_hz + (mode_cw ? CW_PITCH + 250 : 2700);
    for (int i = 0; i < nsig; i++) {
        sig_t *s = &sig[i];
        if (s->kind == SSB) {
            float lvl = db2p(s->db[s->who]) * s->v.env * s->v.env;
            if (lvl <= 0)
                continue;
            double shift = s->who ? 35 : 0; /* the two stations are a little apart */
            for (int b = 0; b < BINS; b++) {
                float f = (float)(left + b * BIN_HZ - s->hz - shift);
                if (f < 150 || f > 2900)
                    continue;
                float shape = 0.04f;
                for (int k = 0; k < 3; k++)
                    shape += (k == 0 ? 1.0f : k == 1 ? 0.45f : 0.18f) * gauss(f - s->v.formant[k], 120 + 50 * k);
                shape *= (f < 300 ? (f - 150) / 150 : 1) * (f > 2700 ? (2900 - f) / 200 : 1);
                float pw = lvl * shape * (0.3f + 1.4f * frand() * frand());
                p[b] += pw;
                double fa = left + b * BIN_HZ;
                if (fa >= pass_lo && fa <= pass_hi)
                    pass += pw;
            }
        } else {
            float lvl;
            float wd = 70;
            double hz = s->hz;
            if (s->kind == CW) {
                lvl = cw_who >= 0 ? db2p(s->db[cw_who] + frange(-1, 1)) : 0;
                hz += cw_who == 1 ? 90 : 0;
            }
            else if (s->kind == CWB)
                lvl = beacon_key ? db2p(s->db[0]) : 0;
            else if (s->kind == CWX) { /* elements of 1 or 3 dits, gaps of 1 or 3, pauses now and then */
                uint32_t h = (uint32_t)(t_now / s->phase) * 2654435761u ^ (uint32_t)s->hz;
                h ^= h >> 15;
                h *= 2246822519u;
                h ^= h >> 13;
                int slot = (int)(t_now / s->phase), on = ((slot / 2) ^ (h >> 7)) & 1;
                if (((uint32_t)(t_now / (s->phase * 40)) * 2654435761u >> 28) < 3) on = 0;
                lvl = on ? db2p(s->db[0]) : 0;
            }
            else if (s->kind == BEACON)
                lvl = db2p(s->db[0] + 7 * sinf(t_now * 0.35f) + 3 * sinf(t_now * 1.3f));
            else
                lvl = 0;
            if (s->kind == DIGI) { /* FT8: stations in a 2.5 kHz group, transmitting 0.5 .. 13.1 s of every 15 s */
                float slot = fmodf(t_now, 15.0f);
                if (slot < 0.5f || slot > 13.1f)
                    continue;
                int cycle = (int)(t_now / 15.0f);
                uint32_t h = 2166136261u ^ (uint32_t)cycle * 16777619u;
                for (int k = 0; k < 14; k++) { /* fourteen stations, each an 8-tone signal 50 Hz wide */
                    h = h * 1103515245u + 12345u;
                    float off = (h >> 8) % 2450, d = -80.0f - (float)((h >> 20) % 20);
                    double hz = s->hz + off + 6.25 * ((int)(t_now * 6.25f + k) % 8);
                    int b = (int)((hz - left) / BIN_HZ);
                    if (b >= 0 && b < BINS)
                        p[b] += db2p(d);
                    if (hz >= pass_lo && hz <= pass_hi)
                        pass += db2p(d);
                }
                continue;
            }
            if (lvl <= 0)
                continue;
            for (int b = 0; b < BINS; b++) {
                float f = (float)(left + b * BIN_HZ - hz);
                if (fabsf(f) > 400)
                    continue;
                p[b] += lvl * gauss(f, wd);
            }
            if (hz >= pass_lo && hz <= pass_hi)
                pass += lvl;
        }
    }
    return pass + db2p(mode_cw ? -129 : -122); /* the noise in the passband */
}

/* ---- colours ------------------------------------------------------------------------------------------------------ */

static px_t wf_lut[256];

static void lut_init(void)
{
    static const struct { float at; int r, g, b; } stops[] = {
        {0.00f, 0, 3, 22}, {0.22f, 0, 12, 70}, {0.40f, 0, 70, 170}, {0.55f, 0, 170, 200},
        {0.68f, 40, 190, 90}, {0.80f, 215, 200, 40}, {0.90f, 225, 110, 20}, {1.00f, 235, 215, 190},
    };
    for (int i = 0; i < 256; i++) {
        float x = i / 255.0f;
        int k = 0;
        while (k < 6 && x > stops[k + 1].at)
            k++;
        float f = (x - stops[k].at) / (stops[k + 1].at - stops[k].at);
        wf_lut[i] = rgb((int)(stops[k].r + (stops[k + 1].r - stops[k].r) * f), (int)(stops[k].g + (stops[k + 1].g - stops[k].g) * f),
                        (int)(stops[k].b + (stops[k + 1].b - stops[k].b) * f));
    }
}

/* ---- the meter ---------------------------------------------------------------------------------------------------- */

#define PIV_X 81.0f
#define PIV_Y 150.0f
#define ARC_R 108.0f
#define SPAN_DEG 34.0f

static px_t meter_bg[MW * MH];
static float needle = 0, needle_v = 0; /* scale fraction 0 .. 1 and its speed */
static float meter_peak_db = -127;

/* Scale position of a level in dB above S0 (S0 = -127 dBm, 6 dB an S unit, S9 = -73 dBm at 60 %). */
static float scale_of(float db)
{
    if (db < 0) db = 0;
    return db <= 54 ? 0.6f * db / 54 : fminf(0.6f + 0.4f * (db - 54) / 60, 1.04f);
}

static void polar(float frac, float r, float *x, float *y)
{
    float a = (frac * 2 - 1) * SPAN_DEG * (float)M_PI / 180;
    *x = PIV_X + r * sinf(a);
    *y = PIV_Y - r * cosf(a);
}

/* Signed distance to a rounded rectangle (negative inside). */
static float rrect_sd(float x, float y, float x0, float y0, float x1, float y1, float r)
{
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f, hx = (x1 - x0) * 0.5f - r, hy = (y1 - y0) * 0.5f - r;
    float qx = fabsf(x - cx) - hx, qy = fabsf(y - cy) - hy;
    float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - r;
}

#define WIN 6 /* the window is this far inside the bezel */

static void meter_background(void)
{
    canvas_t c = {meter_bg, MW, MW, MH};
    for (int y = 0; y < MH; y++)
        for (int x = 0; x < MW; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float outer = rrect_sd(px, py, 0, 0, MW, MH, 9), win = rrect_sd(px, py, WIN, WIN, MW - WIN, MH - WIN, 6);
            int r, g, b;
            if (win < 0) {
                /* the lamp behind the scale: warm, brightest low in the middle */
                float dx = (x - 81) / 95.0f, dy = (y - 92) / 80.0f, d = sqrtf(dx * dx + dy * dy);
                float k = 1.0f - 0.55f * powf(fminf(d, 1.3f), 1.7f);
                r = (int)(214 * k + 6), g = (int)(178 * k * k + 10), b = (int)(112 * k * k * k + 10); /* a dimmed bulb behind ivory */
                if (r > 255) r = 255;
                /* sunk into the panel: the top and left walls cast a shadow on the scale */
                float st = py - WIN, sl = px - WIN, sb = MH - WIN - py, sr = MW - WIN - px;
                float sh = 0.75f * expf(-st / 4.0f) + 0.5f * expf(-sl / 4.0f) + 0.25f * expf(-sb / 2.5f) + 0.2f * expf(-sr / 2.5f);
                if (sh > 0.85f) sh = 0.85f;
                r = (int)(r * (1 - sh)), g = (int)(g * (1 - sh)), b = (int)(b * (1 - sh));
            } else if (outer < 0) {
                /* the bezel slopes down to the window: dark where it faces away from the light (top, left), bright below */
                float t = py / MH, u = px / MW;
                float k = 34 + 70 * t + 26 * u;
                float depth = fminf(win / (WIN - 1.0f), 1); /* 0 at the window, 1 at the outer edge */
                k = k * (0.75f + 0.25f * depth);
                if (-outer < 1.2f) k = py < MH * 0.5f ? 150 : 40; /* the edge of the panel: lit above, dark below */
                if (win < 1.2f && py > MH * 0.6f) k += 50;        /* light catching the lower lip of the window */
                r = g = (int)k, b = (int)(k * 1.06f);
                if (b > 255) b = 255;
            } else {
                r = g = b = 0;
            }
            float aa_o = fminf(fmaxf(0.5f - outer, 0), 1);
            meter_bg[y * MW + x] = rgb((int)(r * aa_o), (int)(g * aa_o), (int)(b * aa_o));
        }
    (void)c;

    /* the S scale: black arc to S9, red beyond */
    for (float f = 0; f <= 1.0f; f += 0.002f) {
        float x, y;
        polar(f, ARC_R, &x, &y);
        if (f <= 0.6f) gfx_disc(&c, x, y, 1.3f, 12, 8, 4, 255);
        else gfx_disc(&c, x, y, 2.3f, 200, 16, 8, 255);
    }
    for (int s = 1; s <= 9; s++) {
        float f = 0.6f * s / 9, x0, y0, x1, y1;
        int major = s & 1;
        polar(f, ARC_R, &x0, &y0);
        polar(f, ARC_R + (major ? 9 : 5), &x1, &y1);
        gfx_line(&c, x0, y0, x1, y1, major ? 2.4f : 1.6f, 12, 8, 4, 255);
        if (major) {
            char t[4];
            snprintf(t, sizeof(t), "%d", s);
            polar(f, ARC_R + 15, &x0, &y0);
            gfx_text(&c, &font_mid, (int)x0, (int)y0 + 5, t, 10, 6, 2, 1);
            gfx_text(&c, &font_mid, (int)x0 + 1, (int)y0 + 5, t, 10, 6, 2, 1);
        }
    }
    for (int d = 10; d <= 60; d += 10) {
        float f = 0.6f + 0.4f * d / 60, x0, y0, x1, y1;
        int major = d % 20 == 0;
        polar(f, ARC_R, &x0, &y0);
        polar(f, ARC_R + (major ? 9 : 5), &x1, &y1);
        gfx_line(&c, x0, y0, x1, y1, major ? 2.4f : 1.6f, 200, 16, 8, 255);
        if (major) {
            char t[5];
            snprintf(t, sizeof(t), "+%d", d);
            polar(f, ARC_R + 15, &x0, &y0);
            gfx_text(&c, &font_small, (int)x0, (int)y0 + 4, t, 190, 12, 6, 1);
            gfx_text(&c, &font_small, (int)x0 + 1, (int)y0 + 4, t, 190, 12, 6, 1);
        }
    }
    gfx_text(&c, &font_mid, 12, 27, "S", 10, 6, 2, 0);
    gfx_text(&c, &font_mid, 13, 27, "S", 10, 6, 2, 0);
    gfx_text(&c, &font_small, MW - 11, 27, "dB", 190, 12, 6, 2);

    /* PO scale, inside */
    for (float f = 0; f <= 1.0f; f += 0.003f) {
        float x, y;
        polar(f, ARC_R - 26, &x, &y);
        gfx_disc(&c, x, y, 0.9f, 20, 110, 110, 255);
    }
    static const char *po[] = {"0", "25", "50", "100"};
    static const float pof[] = {0, 0.33f, 0.62f, 1.0f};
    for (int i = 0; i < 4; i++) {
        float x0, y0, x1, y1;
        polar(pof[i], ARC_R - 26, &x0, &y0);
        polar(pof[i], ARC_R - 31, &x1, &y1);
        gfx_line(&c, x0, y0, x1, y1, 1.6f, 20, 110, 110, 255);
        polar(pof[i], ARC_R - 38, &x0, &y0);
        gfx_text(&c, &font_tiny, (int)x0, (int)y0 + 4, po[i], 20, 110, 110, 1);
    }
    gfx_text(&c, &font_tiny, 12, 74, "PO", 20, 110, 110, 0);
}

/* The needle over the background, the pivot cover and the glass over both. */
static void meter_draw(px_t *fb)
{
    canvas_t c = {fb, FB_W, MW, MH};
    for (int y = 0; y < MH; y++)
        memcpy(fb + y * FB_W, meter_bg + y * MW, MW * sizeof(px_t));
    canvas_t in = c;
    in.p = fb + WIN * FB_W + WIN; /* the needle stays inside the window */
    in.w = MW - 2 * WIN;
    in.h = MH - 2 * WIN;
    float x0, y0, x1, y1;
    polar(needle, 52, &x0, &y0);
    polar(needle, ARC_R + 10, &x1, &y1);
    gfx_line(&in, x0 - WIN + 2.5f, y0 - WIN + 3, x1 - WIN + 2.5f, y1 - WIN + 3, 2.2f, 60, 30, 0, 70); /* shadow on the scale */
    gfx_line(&in, x0 - WIN, y0 - WIN, x1 - WIN, y1 - WIN, 1.8f, 12, 10, 8, 255);
    /* the pivot cover: a dark rounded hood at the bottom */
    gfx_round_rect(&in, 54 - WIN, 88 - WIN, 54, 30, 8, 28, 26, 26, 255);
    gfx_round_rect(&in, 56 - WIN, 89 - WIN, 50, 3, 1, 80, 74, 68, 120);
    gfx_text(&in, &font_tiny, 81 - WIN, 99 - WIN, "SIGNAL", 150, 136, 112, 1);
    /* glass: a soft reflection over the top */
    for (int y = WIN; y < 30; y++)
        for (int x = WIN; x < MW - WIN; x++) {
            float k = (30 - y) / 24.0f, s = 0.5f + 0.5f * sinf((x + y * 0.8f) * 0.035f);
            gfx_blend(&c, x, y, 255, 255, 255, (int)(14 * k * s));
        }
}

/* ---- LED seven-segment display ------------------------------------------------------------------------------------ */

#define LED_R 40 /* navy blue LEDs */
#define LED_G 78
#define LED_B 225

/* One digit (or blank), w x h at x, y, slanted; unlit segments glow faintly, as on a real LED display. */
static void seg7(canvas_t *c, float x, float y, float w, float h, char ch)
{
    static const uint8_t map[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F}; /* gfedcba */
    unsigned on = ch >= '0' && ch <= '9' ? map[ch - '0'] : 0;
    float t = w * 0.2f, x0 = t / 2 + 0.5f, x1 = w - t / 2 - 0.5f, y0 = t / 2, ym = h / 2, y1 = h - t / 2, g = t * 0.55f;
    const float seg[7][4] = {
        {x0 + g, y0, x1 - g, y0}, {x1, y0 + g, x1, ym - g}, {x1, ym + g, x1, y1 - g}, {x0 + g, y1, x1 - g, y1},
        {x0, ym + g, x0, y1 - g}, {x0, y0 + g, x0, ym - g}, {x0 + g, ym, x1 - g, ym},
    };
    const float slant = 0.13f;
    for (int pass = 0; pass < 3; pass++)
        for (int i = 0; i < 7; i++) {
            int lit = on >> i & 1;
            if (pass < 2 && !lit) continue;
            if (pass == 2 && lit) {
                float ax = x + seg[i][0] + (h - seg[i][1]) * slant, ay = y + seg[i][1], bx = x + seg[i][2] + (h - seg[i][3]) * slant,
                      by = y + seg[i][3];
                gfx_line(c, ax, ay, bx, by, t * 0.6f, 120, 150, 255, 90); /* a brighter core */
                continue;
            }
            float ax = x + seg[i][0] + (h - seg[i][1]) * slant, ay = y + seg[i][1], bx = x + seg[i][2] + (h - seg[i][3]) * slant,
                  by = y + seg[i][3];
            if (pass == 0) gfx_line(c, ax, ay, bx, by, t + 4, LED_R, LED_G, LED_B, 45);            /* glow */
            else if (lit) gfx_line(c, ax, ay, bx, by, t, LED_R, LED_G, LED_B, 255);
        }
    for (int i = 0; i < 7; i++)
        if (!(on >> i & 1)) {
            float ax = x + seg[i][0] + (h - seg[i][1]) * slant, ay = y + seg[i][1], bx = x + seg[i][2] + (h - seg[i][3]) * slant,
                  by = y + seg[i][3];
            gfx_line(c, ax, ay, bx, by, t, 50, 53, 60, 255);
        }
}

/* A dark grey window with the frequency in navy LED digits; points are drawn between digits. */
static void led_window(canvas_t *c, int x, int y, int w, int h, const char *s)
{
    gfx_round_rect(c, x, y, w, h, 4, 66, 70, 78, 255);
    gfx_round_rect(c, x + 1, y + 1, w - 2, h - 2, 3, 34, 36, 40, 255);
    for (int j = 0; j < 5; j++) /* the window is set into the panel: shadow under its top edge */
        gfx_fill_alpha(c, x + 2, y + 2 + j, w - 4, 1, 0, 0, 0, 120 - 24 * j);
    int digits = 0;
    for (const char *p = s; *p; p++)
        digits += *p != '.';
    float dh = h - 9, dw = dh * 0.54f, gap = dw * 0.58f, pt = dw * 0.45f;
    float total = digits * dw + (digits - 1) * gap, px = x + w - 8 - total;
    for (const char *p = s; *p; p++) {
        if (*p == '.')
            continue;
        seg7(c, px, y + 4.5f, dw, dh, *p);
        if (p[1] == '.') {
            float cx = px + dw + gap * 0.45f, cy = y + 5 + dh - dw * 0.08f;
            gfx_disc(c, cx, cy, dw * 0.13f + 2, LED_R, LED_G, LED_B, 45);
            gfx_disc(c, cx, cy, dw * 0.13f, LED_R, LED_G, LED_B, 255);
        }
        px += dw + gap;
    }
    (void)pt;
}

/* ---- the right panel ---------------------------------------------------------------------------------------------- */

static char shown_freq[24], shown_s[24], shown_rit[24];
static int shown_mode = -1;

/* Rows y0 .. y1 - 1 of the panel: its background, inside a frame sunk into the front like the meter's. */
static void panel_background(px_t *fb, int y0, int y1)
{
    for (int y = y0; y < y1; y++) {
        float k = y / (float)MH;
        int edge_row = y < 14 || y >= MH - 6;
        px_t plain = rgb((int)(9 - 5 * k), (int)(12 - 6 * k), (int)(19 - 9 * k));
        for (int x = PX; x < FB_W; x++) {
            if (!edge_row && x >= PX + 16 && x < FB_W - 6) { /* inside, away from the frame and its shadow */
                fb[y * FB_W + x] = plain;
                continue;
            }
            float px = x + 0.5f, py = y + 0.5f;
            float outer = rrect_sd(px, py, PX + 1, 0, FB_W, MH, 8), in = rrect_sd(px, py, PX + 4, 3, FB_W - 3, MH - 3, 5);
            int r, g, b;
            if (in < 0) {
                float sh = 0.6f * expf(-(py - 3) / 3.0f) + 0.4f * expf(-(px - PX - 4) / 3.0f);
                r = (int)((9 - 5 * k) * (1 - sh)), g = (int)((12 - 6 * k) * (1 - sh)), b = (int)((19 - 9 * k) * (1 - sh));
            } else if (outer < 0) {
                float t = py / MH, v = 30 + 60 * t;
                if (-outer < 1.2f) v = py < MH * 0.5f ? 120 : 34;
                if (in < 1.2f && py > MH * 0.6f) v += 36;
                r = g = (int)v, b = (int)(v * 1.06f);
            } else {
                r = g = b = 0;
            }
            fb[y * FB_W + x] = rgb(r, g, b);
        }
    }
}

static void badge(canvas_t *c, int x, int y, int w, int h, const char *s, const font_t *f, int br, int bg, int bb, int tr, int tg, int tb)
{
    gfx_round_rect(c, x, y, w, h, 3, br, bg, bb, 255);
    gfx_text(c, f, x + w / 2, y + h - (h - f->ascent + 2) / 2 - 1, s, tr, tg, tb, 1);
}

#define TXT 185, 185, 175 /* night: no pure white */

static void top_row(canvas_t *c)
{
    badge(c, PX + 7, 5, 36, 13, "VFO A", &font_tiny, 22, 38, 58, 120, 155, 190);
    badge(c, PX + 47, 5, 30, 13, mode_cw ? "CW" : "USB", &font_tiny, 170, 112, 30, 18, 12, 0);
    badge(c, FB_W - 30, 5, 24, 13, "RX", &font_tiny, 22, 110, 42, 0, 14, 0);
}

static void s_text(char *t, size_t n, float db)
{
    float over = db - 54;
    if (over > 0) snprintf(t, n, "S9+%d", (int)(over / 10 + 0.5f) * 10 > 0 ? (int)(over / 10 + 0.5f) * 10 : 0);
    else snprintf(t, n, "S%d", db < 0 ? 0 : (int)(db / 6));
    if (!strcmp(t, "S9+0")) snprintf(t, n, "S9");
}

/* Redraws what changed in the panel; adds the rectangles. */
static int panel_draw(px_t *fb, rect_t *r, int force)
{
    canvas_t c = {fb, FB_W, FB_W, FB_H};
    int n = 0;
    char f[24], s[24], rit[24];
    long long hz = (long long)((dial + (mode_cw ? CW_PITCH : 0)) / 10 + 0.5) * 10; /* in CW: the carrier, as on a radio */
    snprintf(f, sizeof(f), "%lld.%03lld.%02lld", hz / 1000000, hz / 1000 % 1000, hz / 10 % 100);
    s_text(s, sizeof(s), meter_peak_db);
    snprintf(rit, sizeof(rit), "%+.2f", rit_hz / 1000);
    if (mode_cw != shown_mode) {
        shown_mode = mode_cw;
        force = 1;
    }
    if (force) {
        panel_background(fb, 0, MH);
        top_row(&c);
        gfx_text(&c, &font_tiny, PX + 8, 83, mode_cw ? "FIL 500" : "FIL 2.4k", 115, 128, 142, 0);
        gfx_text(&c, &font_tiny, PX + 56, 83, mode_cw ? "AGC-F" : "AGC-S", 115, 128, 142, 0);
        gfx_text(&c, &font_tiny, PX + 94, 83, "NB", 70, 76, 84, 0);
        gfx_text(&c, &font_tiny, PX + 112, 83, "PRE", 115, 128, 142, 0);
        r[n++] = (rect_t){PX, 0, FB_W, MH};
        shown_freq[0] = shown_s[0] = shown_rit[0] = 0;
    }
    if (strcmp(s, shown_s)) {
        strcpy(shown_s, s);
        panel_background(fb, 4, 19);
        top_row(&c);
        gfx_text(&c, &font_small, FB_W - 34, 16, s, TXT, 2);
        if (!force) r[n++] = (rect_t){PX, 4, FB_W, 19};
    }
    if (strcmp(f, shown_freq)) {
        strcpy(shown_freq, f);
        panel_background(fb, 20, 74);
        char mhz[24], khz[24], sub[24];
        snprintf(mhz, sizeof(mhz), "%lld", hz / 1000000);
        snprintf(khz, sizeof(khz), "%03lld.", hz / 1000 % 1000);
        snprintf(sub, sizeof(sub), "%02lld", hz / 10 % 100);
        /* the band, small and on top: the one tuned selected, the other (the uplink) not */
        badge(&c, PX + 7, 21, 44, 15, mhz, &font_small, 170, 112, 30, 18, 12, 0);
        gfx_round_rect(&c, PX + 56, 21, 36, 15, 3, 66, 72, 82, 255);
        gfx_round_rect(&c, PX + 57, 22, 34, 13, 2, 14, 18, 26, 255);
        gfx_text(&c, &font_small, PX + 74, 33, "2400", 96, 104, 116, 1);
        gfx_text(&c, &font_tiny, PX + 97, 33, "MHz", 96, 108, 120, 0);
        char led[24];
        snprintf(led, sizeof(led), " %.8s%.4s", khz, sub); /* an unlit digit in front, as on a real display */
        led_window(&c, PX + 6, 39, FB_W - PX - 11, 34, led);
        if (!force) r[n++] = (rect_t){PX, 20, FB_W, 74};
    }
    if (strcmp(rit, shown_rit)) {
        strcpy(shown_rit, rit);
        panel_background(fb, 84, MH - 3);
        int on = rit_hz != 0;
        badge(&c, PX + 8, 86, 24, 13, "RIT", &font_tiny, on ? 170 : 38, on ? 140 : 42, on ? 30 : 50, on ? 18 : 100, on ? 14 : 108,
              on ? 0 : 116);
        gfx_text(&c, &font_mid, PX + 36, 99, rit, on ? 205 : 92, on ? 180 : 100, on ? 100 : 108, 0);
        badge(&c, PX + 84, 86, 24, 13, "XIT", &font_tiny, 38, 42, 50, 100, 108, 116);
        gfx_text(&c, &font_mid, PX + 112, 99, "+0.00", 92, 100, 108, 0);
        if (!force) r[n++] = (rect_t){PX, 84, FB_W, MH - 3};
    }
    return n;
}

/* ---- spectrum and waterfall --------------------------------------------------------------------------------------- */

static void scale_draw(px_t *fb)
{
    canvas_t c = {fb, FB_W, FB_W, FB_H};
    gfx_fill(&c, 0, SCALE_Y, FB_W, WF_Y - SCALE_Y, rgb(8, 9, 13));
    double left = dial - BINS / 2 * BIN_HZ;
    double first = ceil(left / 10000.0) * 10000.0;
    for (double hz = first; hz < left + BINS * BIN_HZ; hz += 5000.0) {
        int x = (int)((hz - left) / BIN_HZ);
        int major = fmod(hz, 10000.0) == 0;
        gfx_fill(&c, x, SCALE_Y, 1, major ? 3 : 2, rgb(90, 98, 112));
        if (major && x > 14 && x < FB_W - 14) {
            char t[12];
            long k = (long)(hz / 1000) % 1000;
            snprintf(t, sizeof(t), ".%03ld", k);
            gfx_text(&c, &font_tiny, x, SCALE_Y + 10, t, 112, 120, 134, 1);
        }
    }
}

/* The CW decoder line: the newest character at the right, TA7W green, OH2UDS amber. */
static void decoder_draw(px_t *fb)
{
    canvas_t c = {fb, FB_W, FB_W, FB_H};
    gfx_fill(&c, 0, DEC_Y, FB_W, DEC_H, rgb(6, 8, 11));
    gfx_fill(&c, 0, DEC_Y, FB_W, 1, rgb(30, 34, 40));
    badge(&c, 2, DEC_Y + 2, 24, 11, "DEC", &font_tiny, mode_cw ? 22 : 26, mode_cw ? 80 : 28, mode_cw ? 40 : 32,
          mode_cw ? 150 : 70, mode_cw ? 220 : 74, mode_cw ? 160 : 80);
    if (!mode_cw) {
        gfx_text(&c, &font_tiny, 32, DEC_Y + 11, "CW decoder: in CW mode", 62, 66, 74, 0);
        return;
    }
    int x = FB_W - 6;
    for (int i = dec_len - 1; i >= 0; i--) {
        char ch[2] = {dec_text[i], 0};
        int w = font_small.g[ch[0] - 32].adv;
        if (x - w < 30) break;
        x -= w;
        if (dec_who[i] == 2) gfx_text(&c, &font_small, x, DEC_Y + 12, ch, 110, 185, 215, 0);
        else if (dec_who[i]) gfx_text(&c, &font_small, x, DEC_Y + 12, ch, 220, 170, 80, 0);
        else gfx_text(&c, &font_small, x, DEC_Y + 12, ch, 120, 210, 140, 0);
    }
    int key = phase == 2 ? (beacon_key ? 2 : -1) : cw_who;
    if (key >= 0) /* the key is down: a cursor */
        gfx_fill(&c, FB_W - 5, DEC_Y + 4, 3, 8, key == 2 ? rgb(110, 185, 215) : key ? rgb(220, 170, 80) : rgb(120, 210, 140));
}

static float spec_y(float db)
{
    float k = (db - DB_BOTTOM) / (DB_TOP - DB_BOTTOM);
    if (k < 0) k = 0;
    if (k > 1) k = 1;
    return SPEC_Y + SPEC_H - 1 - k * (SPEC_H - 2);
}

static void spectrum_draw(px_t *fb)
{
    canvas_t c = {fb, FB_W, FB_W, FB_H};
    for (int y = 0; y < SPEC_H; y++) {
        float k = y / (float)SPEC_H;
        gfx_fill(&c, 0, SPEC_Y + y, FB_W, 1, rgb((int)(10 + 18 * k), (int)(5 + 8 * k), (int)(2 + 2 * k)));
    }
    for (int x = 0; x < FB_W; x += 40)
        for (int y = SPEC_Y; y < SPEC_Y + SPEC_H; y += 2)
            gfx_blend(&c, x, y, 130, 80, 40, 50);
    for (int y = SPEC_Y + SPEC_H - 1; y > SPEC_Y; y -= 13)
        for (int x = 0; x < FB_W; x += 2)
            gfx_blend(&c, x, y, 130, 80, 40, 50);
    /* the receive passband and the dial */
    float lo = mode_cw ? CW_PITCH - 250 : 300, hi = mode_cw ? CW_PITCH + 250 : 2700;
    int p0 = (int)(BINS / 2 + (rit_hz + lo) / BIN_HZ), p1 = (int)(BINS / 2 + (rit_hz + hi) / BIN_HZ + 1);
    gfx_fill_alpha(&c, p0, SPEC_Y, p1 - p0, SPEC_H, 200, 210, 230, 30);
    /* the trace: filled, then its edge */
    float prev = spec_y(10 * log10f(spec_avg[0]));
    for (int x = 0; x < BINS; x++) {
        float y = spec_y(10 * log10f(spec_avg[x]));
        int top = (int)y;
        for (int yy = top; yy < SPEC_Y + SPEC_H; yy++) {
            float k = (yy - top) / 40.0f;
            gfx_blend(&c, x, yy, 215, 135, 55, (int)(135 * (1 - fminf(k, 0.85f))));
        }
        gfx_line(&c, x - 1 + 0.5f, prev, x + 0.5f, y, 1.2f, 225, 190, 140, 255);
        prev = y;
    }
    gfx_fill(&c, BINS / 2 + (int)((rit_hz + (mode_cw ? CW_PITCH : 0)) / BIN_HZ), SPEC_Y, 1, SPEC_H, rgb(80, 170, 200));
    gfx_text(&c, &font_tiny, 3, SPEC_Y + 10, "-60", 150, 110, 80, 0);
    gfx_text(&c, &font_tiny, 3, SPEC_Y + SPEC_H - 4, "-130", 150, 110, 80, 0);
}

static void waterfall_push(px_t *fb)
{
    memmove(fb + (WF_Y + 1) * FB_W, fb + WF_Y * FB_W, (WF_H - 1) * FB_W * sizeof(px_t));
    px_t *row = fb + WF_Y * FB_W;
    for (int x = 0; x < BINS; x++) {
        float db = 10 * log10f(spec_now[x]);
        int i = (int)((db - (DB_BOTTOM + 7)) / (-66.0f - DB_BOTTOM - 7) * 255);
        row[x] = wf_lut[i < 0 ? 0 : i > 255 ? 255 : i];
    }
}

/* ---- the operator ------------------------------------------------------------------------------------------------- */

static float idle = 0, next_hop = 18, rit_timer = 9, phase_t = 0, tuned_t = 0, demo_t = 0; /* demo_t: since the screen came up */
static int hop_index = 0;

void ui_tune(int steps)
{
    dial_target += steps * 10.0;
    dial = dial_target;
    idle = 0;
}

static void go(int p, int cw, double carrier)
{
    phase = p;
    phase_t = 0;
    mode_cw = cw;
    rit_hz = 0;
    dial_target = carrier - (cw ? CW_PITCH : 0);
    tuned_t = t_now + 0.8f; /* the decoder starts once the dial has settled */
}

static void operator_step(float dt)
{
    idle += dt;
    phase_t += dt;
    demo_t += dt;
    if (idle > 12 || demo_t < 12) {
        if (phase == 0 && phase_t > (demo_t < 20 ? 15 : 40))
            go(1, 1, 10489508000.0); /* the CW QSO */
        else if (phase == 1 && phase_t > 15)
            go(2, 1, 10489500000.0); /* the beacon, to decode it */
        else if (phase == 2 && phase_t > 2 * msgs_length(beacon_text, 1, 2.0f) + 3)
            go(3, 0, 10489540000.0); /* FT8 */
        else if (phase == 3 && phase_t > 32) {
            go(0, 0, 10489786300.0);
            next_hop = frange(14, 20);
        }
        if (phase == 0 && demo_t > 20) {
            next_hop -= dt;
            if (next_hop <= 0) {
                static const double qso[] = {10489777000.0, 10489786300.0, 10489763400.0, 10489795700.0};
                hop_index = (hop_index + 1) % 4;
                dial_target = qso[hop_index];
                next_hop = frange(14, 20);
                rit_hz = 0;
                rit_timer = frange(5, 9);
            }
            rit_timer -= dt;
            if (rit_timer <= 0) { /* a touch of RIT now and then */
                rit_hz = rit_hz != 0 ? 0 : (frand() < 0.5f ? 1 : -1) * (float)(10 * (int)frange(3, 15));
                rit_timer = frange(6, 12);
            }
        }
    }
    double d = dial_target - dial;
    if (fabs(d) > 5) {
        double step = d * (1 - expf(-dt / 0.35f));
        if (fabs(step) < 10) step = d > 0 ? 10 : -10;
        if (fabs(step) > fabs(d)) step = d;
        dial += step;
    } else {
        dial = dial_target;
    }
    /* the CW stations key all the time; the decoder follows the one in the passband */
    float qt = t_now - QSO_T0;
    cw_who = msgs_eval(script, SCRIPT_N, 8, qt, mode_cw && phase == 1, tuned_t - QSO_T0);
    beacon_key = msgs_eval(beacon_text, 1, 2.0f, t_now, mode_cw && phase == 2, tuned_t) >= 0;
    if (!(mode_cw && (phase == 1 || phase == 2))) dec_len = 0;
}

/* ---- frames ------------------------------------------------------------------------------------------------------- */

static float meter_db = 0, peak_hold = 0;

void ui_init(px_t *fb)
{
    lut_init();
    band_init();
    meter_background();
    for (int b = 0; b < BINS; b++)
        spec_avg[b] = spec_now[b] = db2p(-129);
    for (int i = 0; i < WF_H; i++) { /* a waterfall that already has some history */
        band_step(0.1f);
        band_spectrum(spec_now);
        waterfall_push(fb);
    }
    meter_draw(fb);
    rect_t r[UI_MAX_RECTS];
    panel_draw(fb, r, 1);
    decoder_draw(fb);
    spectrum_draw(fb);
    scale_draw(fb);
}

int ui_frame(px_t *fb, float dt, rect_t *rects)
{
    int n = 0;
    double old_dial = dial;
    operator_step(dt);
    band_step(dt);
    float pass = band_spectrum(spec_now);
    for (int b = 0; b < BINS; b++)
        spec_avg[b] += (spec_now[b] - spec_avg[b]) * 0.55f;

    /* the meter: AGC-like detector, then a needle with mass and damping */
    float db = 10 * log10f(pass) + 127;
    float k = db > meter_db ? 1 - expf(-dt / 0.01f) : 1 - expf(-dt / 0.25f);
    meter_db += (db - meter_db) * k;
    float target = scale_of(meter_db);
    for (float t = 0; t < dt; t += 0.004f) {
        float acc = 520 * (target - needle) - 30 * needle_v;
        needle_v += acc * 0.004f;
        needle += needle_v * 0.004f;
    }
    if (needle < -0.02f) { needle = -0.02f; needle_v = 0; }
    peak_hold = meter_db > peak_hold ? meter_db : peak_hold - dt * 12;
    meter_peak_db = peak_hold;
    meter_draw(fb);
    rects[n++] = (rect_t){0, 0, MW, MH};

    n += panel_draw(fb, rects + n, 0);
    decoder_draw(fb);
    spectrum_draw(fb);
    waterfall_push(fb);
    if (dial != old_dial)
        scale_draw(fb);
    rects[n++] = (rect_t){0, DEC_Y, FB_W, FB_H};
    return n;
}
