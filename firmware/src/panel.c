/* Front panel: fields, encoder, buttons and the screen (see panel.h). */
#include "panel.h"

#include "board.h"
#if PANEL_TFT
#include "tft.h"
#else
#include "oled.h"
#endif
#include "platform.h"
#include "settings.h"
#include "soc/io_mux_reg.h"
#include "soc/gpio_reg.h"
#include "spectrum.h"

#define TICK_HZ 40000u
#define DEBOUNCE_TICKS (TICK_HZ / 50)      /* 20 ms */
#define LONG_TICKS (TICK_HZ * 8 / 10)       /* K2 held 0.8 s: cancel */
#define REDRAW_TICKS (TICK_HZ / 20)         /* at most 20 screens a second */
#define SPLASH_TICKS (TICK_HZ * 5)          /* the start-up logo: 5 s */
#define TFT_RX_TICKS 8u                     /* while receiving: a screen step every 8 ticks (panel_tick) */
#define BUS_STEPS 4u                        /* I2C steps a tick, about 7 us */
#define ENC_TRANSITIONS 4                   /* quadrature transitions per detent: 4 (most EC11), 2 (half-step types) */
#define ENC_DIR 1                           /* -1 if the encoder turns the wrong way */

enum field { F_MODE, F_FREQ, F_QO, F_WPM, F_X, F_EQ, F_RXOFF, F_TXOFF, F_VOL, F_SPAN, F_LEVEL, F_LO, F_N, /* the main screen */
             F_EQ_BACK = F_N, F_LOW, F_MID, F_HIGH,                      /* the equaliser screen */
             F_LO_BACK, F_LO_FREQ, F_LO_POWER, F_LO_REF, F_ALL };        /* the LO setup (ILI9341 only) */
enum screen { SCR_MAIN, SCR_EQ, SCR_LO };
enum event { E_NONE, E_NEXT, E_PREV, E_OK, E_CANCEL };
enum button_index { B_K1, B_K2, B_K3, B_SW, B_N };

__attribute__((unused)) static const char *const mode_names[MODE_COUNT] = {"CW", "CW-P", "USB", "LSB", "AM", "FM"};
static const uint32_t digit_hz[] = {10000000, 1000000, 100000, 10000, 1000, 100, 10}; /* the frequency cursor positions */
#if !PANEL_TFT
static const uint8_t digit_char[] = {2, 3, 0, 1, 2, 4, 5}; /* ... their characters in "2400" (the first two) and "277.00" */
#endif
#define DIGITS (sizeof(digit_hz) / sizeof(digit_hz[0]))
static const uint32_t off_hz[] = {100000, 10000, 1000, 100, 10}; /* the offset cursor positions ... */
static const uint8_t off_char[] = {3, 4, 5, 7, 8};               /* ... and their characters in "RX+123.45" (kHz) */
#define OFF_DIGITS (sizeof(off_hz) / sizeof(off_hz[0]))
static const uint32_t lo_step[] = {1000000, 100000, 10000, 1000, 100, 10, 1}; /* the LO cursor positions (kHz) ... */
#define LO_DIGITS (sizeof(lo_step) / sizeof(lo_step[0]))                       /* ... characters 0-3, 5-7 of "1660.500" */

struct button {
    uint8_t gpio;
    bool down, used;
    uint32_t count, held;
};

#define PARTS (PANEL_TFT == 1 ? 21u : PANEL_TFT ? 22u : 42u) /* the main screen is drawn in this many parts, one a tick (P_COUNT below) */

static struct {
    bool edit, dirty, lo_lock; /* lo_lock: the ADF4351's lock detect */
    uint8_t screen;              /* enum screen */
    uint8_t sel, cur, ocur, lcur; /* field, frequency cursor, offset cursor, LO cursor */
    struct settings ed; /* the values being edited */
    uint32_t old_hz;    /* the frequency before the edit, for a cancel */
    uint8_t old_vol;    /* the volume, likewise */
    uint8_t span, old_span; /* the waterfall's span and colour level (spectrum.h; ILI9341 only, not saved) */
    uint8_t level, old_level;
    unsigned enc_state;
    int enc_acc;
    unsigned part, wait; /* drawing: the next part (PARTS: none), ticks to the next redraw */
    enum panel_state state;
    struct button b[B_N];
} ui = {.sel = F_FREQ, .cur = 5, .ocur = 2, .lcur = 3, .part = PARTS, .span = SPEC_SPANS - 1, .level = SPEC_LEVEL_DEFAULT};


/* ---- input --------------------------------------------------------------------------------------------------------- */

COLD(panel_input_pin) static void input_pin(unsigned gpio)
{
    REG(GPIO_ENABLE_W1TC_REG) = 1u << gpio;
    REG(PERIPHS_IO_MUX_GPIO0_U + 4 * gpio) = (PIN_FUNC_GPIO << MCU_SEL_S) | FUN_IE | FUN_PU;
}

static int encoder(uint32_t in)
{
    static const int8_t step[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
    ui.enc_state = ((ui.enc_state << 2) | ((in >> PANEL_ENC_A) & 1) << 1 | ((in >> PANEL_ENC_B) & 1)) & 15;
    ui.enc_acc += step[ui.enc_state];
    if (ui.enc_acc >= ENC_TRANSITIONS) {
        ui.enc_acc = 0;
        return ENC_DIR;
    }
    if (ui.enc_acc <= -ENC_TRANSITIONS) {
        ui.enc_acc = 0;
        return -ENC_DIR;
    }
    return 0;
}

/* One event per tick. K1, K3 and the encoder push act when pressed; K2 when released (previous / left) or after LONG_TICKS (cancel). */
static enum event buttons(uint32_t in)
{
    for (unsigned i = 0; i < B_N; i++) {
        struct button *b = &ui.b[i];
        bool low = !(in >> b->gpio & 1);
        if (low == b->down) {
            b->count = 0;
        } else if (++b->count >= DEBOUNCE_TICKS) {
            b->count = 0;
            b->down = low;
            if (low) {
                b->held = 0;
                b->used = i != B_K2;
                if (i != B_K2)
                    return i == B_K1 ? E_NEXT : E_OK;
            } else if (i == B_K2 && !b->used) {
                return E_PREV;
            }
        }
        if (i == B_K2 && b->down && !b->used && ++b->held >= LONG_TICKS) {
            b->used = true;
            return E_CANCEL;
        }
    }
    return E_NONE;
}

/* ---- fields -------------------------------------------------------------------------------------------------------- */

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static bool offset_field(unsigned f) { return f == F_RXOFF || f == F_TXOFF; }

/* The next field of the screen in direction d (+-1). */
static void select_next(int d)
{
    int lo = ui.screen == SCR_EQ ? F_EQ_BACK : ui.screen == SCR_LO ? F_LO_BACK : 0, n = ui.screen ? F_LO_BACK - F_EQ_BACK : F_N;
    ui.sel = (uint8_t)(lo + ((int)ui.sel - lo + d + n) % n);
#if PANEL_TFT == 1
    if (ui.sel == F_WPM && settings.mode != MODE_CWP) /* the speed is shown with the paddle only */
        ui.sel = (uint8_t)(F_WPM + d);
#else
    if (ui.sel >= F_SPAN && ui.sel < F_N) /* no waterfall */
        ui.sel = (uint8_t)(d > 0 ? F_MODE : F_VOL);
#endif
}

/* To the equaliser screen (its LOW band selected), the LO setup (FREQ) or back to the main screen (EQ or LO selected). */
static void to_screen(enum screen s)
{
    ui.sel = s == SCR_EQ ? F_LOW : s == SCR_LO ? F_LO_FREQ : ui.screen == SCR_EQ ? F_EQ : F_LO;
    ui.screen = (uint8_t)s;
}

static unsigned edit_value(int d)
{
    struct settings *e = &ui.ed;
    switch (ui.sel) {
    case F_MODE:
        e->mode = (uint8_t)(((int)e->mode + d % MODE_COUNT + MODE_COUNT) % MODE_COUNT);
        return 0;
    case F_FREQ: {
        int64_t hz = (int64_t)e->dial_hz + (int64_t)d * digit_hz[ui.cur];
        e->dial_hz = hz < DIAL_MIN_HZ ? DIAL_MIN_HZ : hz > DIAL_MAX_HZ ? DIAL_MAX_HZ : (uint32_t)hz;
        settings.dial_hz = e->dial_hz; /* tuned at once */
        return PANEL_TUNE;
    }
    case F_WPM:
        e->wpm = (uint8_t)clamp(e->wpm + d, WPM_MIN, WPM_MAX);
        return 0;
    case F_VOL:
        e->volume = (uint8_t)clamp(e->volume + d, 0, VOL_MAX);
        settings.volume = e->volume; /* heard at once */
        return 0;
    case F_SPAN:
        ui.span = (uint8_t)clamp(ui.span + d, 0, SPEC_SPANS - 1);
        spectrum_span(ui.span); /* seen at once */
        return 0;
    case F_LEVEL:
        ui.level = (uint8_t)clamp(ui.level + d, 1, SPEC_LEVEL_MAX);
        spectrum_level(ui.level);
        return 0;
    case F_QO:
        e->qo100 ^= d & 1;
        return 0;
    case F_X:
        e->thermal ^= d & 1;
        return 0;
    case F_LOW:
    case F_MID:
    case F_HIGH:
        e->eq[ui.sel - F_LOW] = (uint8_t)clamp(e->eq[ui.sel - F_LOW] + d, 1, EQ_MAX);
        return 0;
    case F_RXOFF:
    case F_TXOFF: {
        int32_t *o = ui.sel == F_RXOFF ? &e->rx_off_hz : &e->tx_off_hz;
        *o = clamp(*o + d * (int)off_hz[ui.ocur], -OFFSET_MAX_HZ, OFFSET_MAX_HZ);
        return 0;
    }
    case F_LO_FREQ:
        e->lo_khz = (uint32_t)clamp((int)e->lo_khz + d * (int)lo_step[ui.lcur], LO_MIN_KHZ, LO_MAX_KHZ);
        return 0;
    case F_LO_POWER:
        e->lo_power = (uint8_t)clamp(e->lo_power + d, 0, LO_POWERS - 1);
        return 0;
    case F_LO_REF:
        e->lo_ref = (uint8_t)clamp(e->lo_ref + d, 0, LO_REFS - 1);
        return 0;
    }
    return 0;
}

static unsigned cancel(void)
{
    ui.edit = false;
    settings.volume = ui.old_vol;
    if (ui.span != ui.old_span)
        spectrum_span(ui.span = ui.old_span);
    spectrum_level(ui.level = ui.old_level);
    if (ui.sel == F_FREQ && settings.dial_hz != ui.old_hz) {
        settings.dial_hz = ui.old_hz;
        return PANEL_TUNE;
    }
    return 0;
}

static unsigned dispatch(enum event e)
{
    switch (e) {
    case E_OK:
        if (!ui.edit) {
            if (ui.sel == F_EQ || ui.sel == F_LO || ui.sel == F_EQ_BACK || ui.sel == F_LO_BACK) {
                to_screen(ui.sel == F_EQ ? SCR_EQ : ui.sel == F_LO ? SCR_LO : SCR_MAIN);
                return 0;
            }
            ui.ed = settings;
            ui.old_hz = settings.dial_hz;
            ui.old_vol = settings.volume;
            ui.old_span = ui.span;
            ui.old_level = ui.level;
            ui.edit = true;
            return 0;
        }
        settings = ui.ed;
        ui.edit = false;
        return PANEL_SAVE | PANEL_TUNE;
    case E_NEXT:
        if (!ui.edit)
            select_next(1);
        else if (ui.sel == F_FREQ && ui.cur + 1u < DIGITS)
            ui.cur++;
        else if (offset_field(ui.sel) && ui.ocur + 1u < OFF_DIGITS)
            ui.ocur++;
        else if (ui.sel == F_LO_FREQ && ui.lcur + 1u < LO_DIGITS)
            ui.lcur++;
        return 0;
    case E_PREV:
        if (!ui.edit)
            select_next(-1);
        else if (ui.sel == F_FREQ)
            ui.cur = ui.cur ? ui.cur - 1 : 0;
        else if (offset_field(ui.sel))
            ui.ocur = ui.ocur ? ui.ocur - 1 : 0;
        else if (ui.sel == F_LO_FREQ)
            ui.lcur = ui.lcur ? ui.lcur - 1 : 0;
        else
            return cancel();
        return 0;
    case E_CANCEL:
        if (!ui.edit && ui.screen)
            to_screen(SCR_MAIN);
        return ui.edit ? cancel() : 0;
    case E_NONE:
        break;
    }
    return 0;
}

/* ---- screen -------------------------------------------------------------------------------------------------------- */

/* v as `digits` decimal digits (with leading zeros) at s; returns the end. */
static char *put_digits(char *s, uint32_t v, unsigned digits)
{
    for (unsigned i = digits; i--; v /= 10)
        s[i] = (char)('0' + v % 10);
    s[digits] = 0;
    return s + digits;
}

static char *put_text(char *s, const char *t)
{
    while (*t)
        *s++ = *t++;
    *s = 0;
    return s;
}

/* The frequency as shown: MHz ("2400", or "10489" in QO-100 mode) and the rest ("277.00"); made once a redraw (64-bit
 * divisions are slow). */
static char freq_mhz[8], freq_rest[8];

static void freq_text(const struct settings *v, char *mhz, char *rest)
{
    /* 32-bit only: it runs while receiving, where a 64-bit division (the ROM's __udivdi3) takes too long */
    uint32_t m = v->dial_hz / 1000000, hz = v->dial_hz % 1000000;
    if (v->qo100) {
        m += (uint32_t)(QO100_DOWNLINK_HZ / 1000000);
        hz += (uint32_t)(QO100_DOWNLINK_HZ % 1000000);
        if (hz >= 1000000) {
            hz -= 1000000;
            m++;
        }
    }
    put_digits(mhz, m, m >= 10000 ? 5 : 4);
    char *e = put_digits(rest, hz / 1000, 3);
    *e++ = '.';
    put_digits(e, hz % 1000 / 10, 2);
}

#if !PANEL_TFT

static unsigned text_width(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return 6 * n;
}

/* A small field: underlined while selected, inverse video while edited. */
static void field(unsigned page, unsigned x, const char *s, enum field f)
{
    unsigned x1 = x + text_width(s);
    oled_text(page, x, s);
    if (ui.sel != f)
        return;
    if (ui.edit)
        oled_invert(page, x ? x - 1 : 0, x1);
    else
        oled_line(page, x, x1 - 1, 0x80);
}

/* A large field (twice the size, pages `page` and `page` + 1): underlined while selected, inverse video while edited. */
static void big_field(unsigned page, unsigned x, const char *s, enum field f)
{
    unsigned x1 = oled_big(page, x, s) - 2; /* without the gap after the last character */
    if (ui.sel != f)
        return;
    if (ui.edit) {
        oled_invert(page, x ? x - 1 : 0, x1 + 1);
        oled_invert(page + 1, x ? x - 1 : 0, x1 + 1);
    } else {
        oled_line(page + 1, x, x1, 0x80);
    }
}

/* An offset as "RX+123.45" (kHz) on the last line: underlined while selected, the digit under the cursor inverted while edited. */
static void offset(unsigned x, const char *name, int32_t hz, enum field f)
{
    char s[12], *e = put_text(s, name);
    uint32_t a = (uint32_t)(hz < 0 ? -hz : hz) / 10;
    *e++ = hz < 0 ? '-' : '+';
    e = put_digits(e, a / 100, 3);
    *e++ = '.';
    put_digits(e, a % 100, 2);
    oled_text(7, x, s);
    if (ui.sel != f)
        return;
    oled_line(7, x, x + text_width(s) - 1, 0x80);
    if (ui.edit) {
        unsigned d = x + 6 * off_char[ui.ocur];
        oled_invert(7, d - 1, d + 5);
    }
}

/* What the radio does, top right and twice the size: RX, or TX inverted. */
static void radio_state(void)
{
    oled_big(0, 104, ui.state == PANEL_TX ? "TX" : "RX");
    if (ui.state != PANEL_RX) {
        oled_invert(0, 101, 128);
        oled_invert(1, 101, 128);
    }
}

/*
 * The equaliser screen, everything twice the size:
 *
 *   EQ                 RX      K3 on EQ (or K2 held) returns to the main screen
 *   LOW  ########--  8         one bar segment a level; the level inverted while edited
 *   MID  #####-----  5
 *   HIGH ###-------  3
 */
static void draw_eq(unsigned part, const struct settings *v)
{
    static const char *const names[3] = {"LOW", "MID", "HIGH"};
    if (part == 0) {
        oled_clear(0);
        oled_clear(1);
        big_field(0, 0, "EQ", F_EQ_BACK);
        radio_state();
        return;
    }
    if (part > 3)
        return;
    unsigned b = part - 1, page = 2 * part, level = v->eq[b];
    oled_clear(page);
    oled_clear(page + 1);
    unsigned end = oled_big(page, 0, names[b]) - 2;
    if (ui.sel == F_LOW + b && !ui.edit)
        oled_line(page + 1, 0, end, 0x80);
    for (unsigned i = 0; i < EQ_MAX; i++) { /* the bar: full segments up to the level, a dot line after it */
        unsigned x = 52 + 5 * i;
        oled_line(page, x, x + 4, i < level ? 0xF8 : 0);
        oled_line(page + 1, x, x + 4, i < level ? 0x1F : 0x10);
    }
    char s[3] = {level >= 10 ? '1' : ' ', (char)('0' + level % 10), 0};
    unsigned x = level >= 10 ? 104 : 116;
    oled_big(page, x, s + (level < 10));
    if (ui.sel == F_LOW + b && ui.edit) {
        oled_invert(page, x - 1, 128);
        oled_invert(page + 1, x - 1, 128);
    }
}

/*
 *   USB   2 7 7 . 0 0           the frequency's kHz and 10 Hz digits three times as wide and five times as tall (35 rows),
 *   RX    2 7 7 . 0 0           against the right edge; at the left the mode, what the radio does (TX inverted) and the MHz
 *         2 7 7 . 0 0           digits, small and on the big digits' baseline
 *   2400  2 7 7 . 0 0
 *
 *   QO OFF WPM 15 X ON   EQ    QO-100 (downlink shown), CW speed, X: crystal drift correction; EQ opens the equaliser screen
 *   VOL 17                     the receive audio volume
 *   RX+000.00     TX+000.00    receive and transmit offsets in kHz (in every mode)
 *
 * The digit under the frequency cursor is inverted while edited. In QO-100 mode the frequency shown is the downlink, 10489 and
 * 777.00 for a dial of 2400.277.00. One part a tick, so that no tick runs over.
 */
#define HUGE_X 3u                                 /* the kHz digits: three times as wide ... */
#define HUGE_Y 5u                                 /* ... and five times as tall */
#define HUGE_STEP (6 * HUGE_X)                    /* a digit and its gap */
#define HUGE_LEFT (128 - 5 * HUGE_STEP - 2 * HUGE_X + HUGE_X) /* five digits and a point, the last gap off the edge */

/* The x of character c of the big text: five columns and a gap each, the point one column. */
static unsigned huge_x(unsigned c) { return HUGE_LEFT + HUGE_STEP * c - (c > 3 ? 4 * HUGE_X : 0); }

/* The main screen's parts, one a tick: each costs at most a few microseconds of the 25 us. */
enum { P_TEXT, P_LEFT, P_MHZ, P_BIG = P_MHZ + 5, P_MARK = P_BIG + 6 * 5, P_ROW, P_VOL, P_RXOFF, P_TXOFF, P_COUNT };
_Static_assert(PARTS == P_COUNT, "PARTS");

static void draw(unsigned part)
{
    const struct settings *v = ui.edit ? &ui.ed : &settings;
    char s[16], *m = freq_mhz, *r = freq_rest;
    if (ui.screen) {
        draw_eq(part, v);
        return;
    }
    if (part == P_TEXT) {
        freq_text(v, m, r);
    } else if (part == P_LEFT) { /* the left column */
        for (unsigned p = 0; p < 5; p++)
            oled_clear(p);
        field(0, 0, mode_names[v->mode], F_MODE);
        oled_text(1, 0, ui.state == PANEL_TX ? "TX" : "RX");
        if (ui.state != PANEL_RX)
            oled_invert(1, 0, 12);
    } else if (part < P_BIG) { /* the MHz digits, small, on the big digits' baseline: one a part */
        unsigned c = part - P_MHZ, d = 6 * c;
        if (!m[c])
            return;
        char one[2] = {m[c], 0};
        oled_scaled(7 * HUGE_Y - 7, d, one, 1, 1);
        if (ui.sel == F_FREQ && ui.edit && ui.cur < 2 && c == digit_char[ui.cur] + (unsigned)(m[4] != 0)) {
            oled_invert(3, d ? d - 1 : 0, d + 5);
            oled_invert(4, d ? d - 1 : 0, d + 5);
        }
    } else if (part < P_MARK) { /* the big digits: one column a part */
        unsigned c = (part - P_BIG) / 5, k = (part - P_BIG) % 5;
        if (r[c] == '.' && k != 1)
            return;
        oled_scaled_column(0, huge_x(c) + (r[c] == '.' ? 0 : k * HUGE_X), r[c], k, HUGE_X, HUGE_Y);
    } else if (part == P_MARK) {
        if (ui.sel == F_FREQ) {
            oled_line(4, 0, 128, 0x40);
            if (ui.edit && ui.cur >= 2) {
                unsigned dx = huge_x(digit_char[ui.cur]);
                for (unsigned p = 0; p < 5; p++)
                    oled_invert(p, dx - 1, dx + 5 * HUGE_X + 1);
            }
        }
    } else if (part == P_ROW) {
        oled_clear(5);
        oled_clear(6);
        field(5, 0, v->qo100 ? "QO-100" : "QO OFF", F_QO);
        put_digits(put_text(s, "WPM "), v->wpm, 2);
        field(5, 40, s, F_WPM);
        field(5, 82, v->thermal ? "X ON" : "X OFF", F_X);
        field(5, 116, "EQ", F_EQ);
    } else if (part == P_VOL) {
        put_digits(put_text(s, "VOL "), v->volume, 2);
        field(6, 0, s, F_VOL);
    } else if (part == P_RXOFF) {
        oled_clear(7);
        offset(0, "RX", v->rx_off_hz, F_RXOFF);
    } else if (part == P_TXOFF) {
        offset(72, "TX", v->tx_off_hz, F_TXOFF);
    }
}

#elif PANEL_TFT == 2

/*
 * The main screen, ILI9341 320 x 240 (ILI9488 480 x 320: the sizes in brackets):
 *
 *   USB                                RX     mode 3 (4) times the size; what the radio does on green (RX) or red (TX)
 *
 *    2400.277.00                              the frequency, digits 24 x 56 (42 x 84) pixels
 *
 *   QO OFF      WPM 15      X ON        EQ    2 (3) times the size
 *   RX+000.00     VOL 17    TX+000.00    the offsets and the receive audio volume
 *
 * A selected field is yellow and underlined, an edited one black on yellow (the frequency and the offsets: the digit under the
 * cursor). The equaliser screen has EQ and the state at the top and a row for each band: its name, a bar of ten segments and the
 * level. Every slot of tft.c is set by one part; tft.c sends only what changed.
 */
#define C_BG 0x000000u
#define C_TEXT 0xFFFFFFu
#define C_FREQ 0x60E0FFu
#define C_MARK 0xFFD000u /* selected, edited */
#define C_BAR 0x40D040u
#define C_RX 0x00A000u
#define C_TX 0xE00000u

#if TFT_W == 480 /* ILI9488 */
#define M 8u           /* margin */
#define TOP_S 4u       /* mode and state: scale */
#define FREQ_SX 7u     /* "10489.777.00": ten digits of 6 * FREQ_SX pixels and two points of half that, centred */
#define FREQ_SY 12u
#define FREQ_X 9u
#define FREQ_Y 70u
#define ROW_S 3u       /* fields and offsets */
#define ROW_Y 190u
#define WPM_X 150u
#define X_X 292u
#define OFF_Y 250u
#define EQ_S 5u        /* equaliser screen: band names and levels */
#define EQ_Y 90u
#define EQ_DY 75u
#define EQ_BAR_X 150u
#define EQ_BAR_SX 3u
#else /* ILI9341, 320 x 240 */
#define M 6u
#define TOP_S 3u
#define FREQ_SX 4u
#define FREQ_SY 8u
#define FREQ_X 28u
#define FREQ_Y 52u
#define ROW_S 2u
#define ROW_Y 145u
#define WPM_X 100u
#define X_X 196u
#define OFF_Y 195u
#define EQ_S 4u
#define EQ_Y 50u
#define EQ_DY 60u
#define EQ_BAR_X 110u
#define EQ_BAR_SX 2u
#endif
#define DIGIT_W (6u * FREQ_SX)
static const uint8_t freq_char[DIGITS] = {3, 4, 6, 7, 8, 10, 11}; /* the cursor digits in " 2400.277.00" */

enum { P_TEXT, P_MODE, P_STATE, P_FREQ, P_QO = P_FREQ + 12, P_WPM, P_X, P_EQ, P_RXOFF, P_TXOFF, P_VOL, P_COUNT }; /* also the slots */
_Static_assert(PARTS == P_COUNT && P_COUNT <= TFT_SLOTS, "PARTS"); /* slot ids 0 .. P_COUNT - 1 */

static char freq12[13]; /* " 2400.277.00" or "10489.777.00" */

/* A field: yellow and underlined while selected, black on yellow while edited (only character `inv` of it, if one is given). */
static void field(unsigned slot, unsigned x, unsigned y, unsigned len, const char *s, unsigned scale, enum field f, uint32_t fg,
                  unsigned inv)
{
    if (ui.sel != f)
        tft_text(slot, x, y, len, s, scale, scale, fg, C_BG, 0, TFT_NONE);
    else if (!ui.edit)
        tft_text(slot, x, y, len, s, scale, scale, C_MARK, C_BG, TFT_UNDERLINE, TFT_NONE);
    else if (inv != TFT_NONE)
        tft_text(slot, x, y, len, s, scale, scale, C_MARK, C_BG, 0, inv);
    else
        tft_text(slot, x, y, len, s, scale, scale, C_MARK, C_BG, TFT_INVERT, TFT_NONE);
}

static void radio_state(void)
{
    tft_text(P_STATE, TFT_W - M - 12 * TOP_S, M, 2, ui.state == PANEL_TX ? "TX" : "RX", TOP_S, TOP_S, C_TEXT,
             ui.state == PANEL_TX ? C_TX : C_RX, 0, TFT_NONE);
}

static void offset(unsigned slot, unsigned x, const char *name, int32_t hz, enum field f)
{
    char s[12], *e = put_text(s, name);
    uint32_t a = (uint32_t)(hz < 0 ? -hz : hz) / 10;
    *e++ = hz < 0 ? '-' : '+';
    e = put_digits(e, a / 100, 3);
    *e++ = '.';
    put_digits(e, a % 100, 2);
    field(slot, x, OFF_Y, 9, s, ROW_S, f, C_TEXT, ui.edit && ui.sel == f ? off_char[ui.ocur] : TFT_NONE);
}

static void draw_eq(unsigned part, const struct settings *v)
{
    static const char *const names[3] = {"LOW", "MID", "HIGH"};
    if (part == 1) {
        field(1, M, M, 2, "EQ", TOP_S, F_EQ_BACK, C_TEXT, TFT_NONE);
    } else if (part == 2) {
        radio_state();
    } else if (part >= 3 && part < 12) {
        unsigned b = (part - 3) % 3, y = EQ_Y + EQ_DY * b, level = v->eq[b];
        char s[12];
        if (part < 6) {
            tft_text(part, M, y, 4, names[b], EQ_S, EQ_S, ui.sel == F_LOW + b && !ui.edit ? C_MARK : C_TEXT, C_BG,
                     ui.sel == F_LOW + b && !ui.edit ? TFT_UNDERLINE : 0, TFT_NONE);
        } else if (part < 9) {
            for (unsigned i = 0; i < EQ_MAX; i++)
                s[i] = i < level ? '\x7f' : '_';
            tft_text(part, EQ_BAR_X, y, EQ_MAX, s, EQ_BAR_SX, EQ_S, C_BAR, C_BG, 0, TFT_NONE);
        } else {
            s[0] = level >= 10 ? '1' : ' ';
            s[1] = (char)('0' + level % 10);
            bool edit = ui.sel == F_LOW + b && ui.edit;
            tft_text(part, TFT_W - M - 12 * EQ_S, y, 2, s, EQ_S, EQ_S, edit ? C_MARK : C_TEXT, C_BG, edit ? TFT_INVERT : 0, TFT_NONE);
        }
    }
}

static void draw(unsigned part)
{
    static int shown = -1; /* the screen on the display: 0 main, 1 equaliser */
    const struct settings *v = ui.edit ? &ui.ed : &settings;
    char s[16];
    if (part == P_TEXT) {
        if (shown != ui.screen) {
            shown = ui.screen;
            tft_clear(C_BG);
        }
        freq_text(v, freq_mhz, freq_rest);
        char *e = put_text(freq12, freq_mhz[4] ? "" : " ");
        e = put_text(e, freq_mhz);
        *e++ = '.';
        put_text(e, freq_rest);
        return;
    }
    if (ui.screen) {
        draw_eq(part, v);
        return;
    }
    if (part == P_MODE) {
        field(P_MODE, M, M, 4, mode_names[v->mode], TOP_S, F_MODE, C_TEXT, TFT_NONE);
    } else if (part == P_STATE) {
        radio_state();
    } else if (part < P_QO) {
        unsigned c = part - P_FREQ, x = FREQ_X + DIGIT_W * c - (c > 5 ? DIGIT_W / 2 : 0) - (c > 9 ? DIGIT_W / 2 : 0); /* the points are narrow */
        char ch[2] = {freq12[c], 0};
        bool point = ch[0] == '.', sel = ui.sel == F_FREQ, cursor = sel && ui.edit && freq_char[ui.cur] == c;
        tft_text(part, x, FREQ_Y, 1, ch, FREQ_SX, FREQ_SY, cursor || (sel && !ui.edit) ? C_MARK : C_FREQ, C_BG,
                 (point ? TFT_NARROW : 0) | (cursor ? TFT_INVERT : 0) | (sel && !ui.edit ? TFT_UNDERLINE : 0), TFT_NONE);
    } else if (part == P_QO) {
        field(P_QO, M, ROW_Y, 6, v->qo100 ? "QO-100" : "QO OFF", ROW_S, F_QO, C_TEXT, TFT_NONE);
    } else if (part == P_WPM) {
        put_digits(put_text(s, "WPM "), v->wpm, 2);
        field(P_WPM, WPM_X, ROW_Y, 6, s, ROW_S, F_WPM, C_TEXT, TFT_NONE);
    } else if (part == P_X) {
        field(P_X, X_X, ROW_Y, 5, v->thermal ? "X ON" : "X OFF", ROW_S, F_X, C_TEXT, TFT_NONE);
    } else if (part == P_EQ) {
        field(P_EQ, TFT_W - M - 12 * ROW_S, ROW_Y, 2, "EQ", ROW_S, F_EQ, C_TEXT, TFT_NONE);
    } else if (part == P_RXOFF) {
        offset(P_RXOFF, M, "RX", v->rx_off_hz, F_RXOFF);
    } else if (part == P_TXOFF) {
        offset(P_TXOFF, TFT_W - M - 54 * ROW_S, "TX", v->tx_off_hz, F_TXOFF);
    } else if (part == P_VOL) {
        put_digits(put_text(s, "VOL "), v->volume, 2);
        field(P_VOL, (TFT_W - 36 * ROW_S) / 2, OFF_Y, 6, s, ROW_S, F_VOL, C_TEXT, TFT_NONE);
    }
}

#elif PANEL_TFT == 1

/*
 * The ILI9341 main screen, as in the display demo (display-demo/), made of the pictures of tools/ui/uigen.c (ui_assets.h):
 *
 *   +-------------------+------------------+---+
 *   |  S meter, needle  |                  |   |
 *   |  lit from behind  |    waterfall     | s |   the waterfall: the newest line at the right, moving left; the
 *   +-------------------+   (frequency:    | p |   spectrum: bars from its left edge; both with the lowest
 *   | VFO A MODE  S9 RX |   top lowest,    | e |   frequency at the top and the dial in the middle (its line)
 *   | WPM SPAN LVL VOL  |   the dial in    | c |   CW speed (CW-P only); the waterfall's span and colour level; volume
 *   | [M| 7 7 7. 0 0 ]  |   the middle)    |   |   the MHz turned (read upwards), kHz and 10 Hz
 *   | [QO-100] X ON EQ LO|                  |   |   QO-100 mode, crystal drift correction, the equaliser, the LO (lit: locked)
 *   | RIT -012.34 XIT.. |                  |   |   receive and transmit offsets (kHz), lit when not zero
 *   +-------------------+------------------+---+
 *
 * The equaliser screen and the LO setup (the ADF4351: frequency, output power, reference) are drawn over the panel. A selected
 * field has an amber line under it; an edited one turns amber (the frequency, the offsets and the LO frequency: the digit under
 * the cursor). The needle follows the receiver's AGC level (panel_meter()) with a little mass, as a real meter's. The waterfall
 * and the spectrum come from spectrum.c, a line whenever the screen has sent the one before (spectrum()).
 */
#include "ui_assets.h"

#define PX UI_PX
#define PY UI_PY
#define LOW_Y UI_LOW_Y
#define C_MARK 0xE54Au /* amber, RGB565 */
#define C_BAR 0x3507u  /* equaliser bars: lit, unlit */
#define C_BAR_OFF 0x1142u
#define EQ_Y(b) (146u + 30u * (b)) /* the equaliser's rows */
#define EQ_STEP 9u

enum { S_BG, S_LOWER, S_MODE, S_SM, S_STATE, S_MHZ, S_QO, S_LED, S_WPM, S_X, S_RIT, S_RXOFF, S_XIT, S_TXOFF, S_VOL, S_SPAN,
       S_LEVEL, S_LO, S_NEEDLE, S_EQBAR, S_EQREST = S_EQBAR + 3, S_EQV = S_EQREST + 3, S_UNMARK = S_EQV + 3, S_MARK, S_SPEC, S_COUNT };
_Static_assert(S_COUNT <= TFT_SLOTS, "slots");

enum { P_TEXT, P_LOWER, P_MODE, P_STATE, P_MHZ, P_QO, P_LED, P_WPM, P_X, P_RIT, P_RXOFF, P_XIT, P_TXOFF, P_VOL, P_SPAN, P_LEVEL, P_LO, P_EQB,
       P_MARK = P_EQB + 3, P_COUNT };
_Static_assert(PARTS == P_COUNT, "PARTS");

/* The line under each field (enum field order): x, y, w. */
static const uint16_t marks[F_ALL][3] = {
    {PX + 47, PY + 19, 32}, {PX + 6, PY + 74, 147}, {PX + 8, PY + 86, 40}, {PX + 6, PY + 34, 36}, {PX + 52, PY + 86, 32},
    {PX + 90, PY + 86, 16}, {PX + 8, PY + 102, 70}, {PX + 82, PY + 102, 70}, {PX + 116, PY + 34, 34}, {PX + 44, PY + 34, 42},
    {PX + 88, PY + 34, 26}, {PX + 120, PY + 86, 28},
    {6, 127, 96}, {4, EQ_Y(0) + 19, 40}, {4, EQ_Y(1) + 19, 40}, {4, EQ_Y(2) + 19, 40},
    {6, 127, 80}, {4, EQ_Y(0) + 19, 44}, {4, EQ_Y(1) + 19, 54}, {4, EQ_Y(2) + 19, 36},
};

static int shown = -1;  /* the screen on the display: -1 none yet, 0 main, 1 equaliser */
static uint8_t marked = 0xFF;

static void pic(unsigned id, unsigned k)
{
    const struct tft_pic *p = &ui_pics[k];
    tft_img(id, p->x, p->y, p->w, p->h, p->at, p->w, false);
}

static bool edited(enum field f) { return ui.edit && ui.sel == f; }

static void offset(unsigned slot, unsigned x, int32_t hz, enum field f)
{
    char s[8];
    uint32_t a = (uint32_t)(hz < 0 ? -hz : hz) / 10;
    s[0] = hz < 0 ? '-' : '+';
    char *e = put_digits(s + 1, a / 100, 3);
    *e++ = '.';
    put_digits(e, a % 100, 2);
    tft_cells(slot, x, PY + 88, 46, hz ? UI_F_OFF_ON : UI_F_OFF_OFF, UI_F_OFF_CUR, edited(f) ? off_char[ui.ocur] - 2u : TFT_NONE, 0, s);
}

/* The background under a box of the screen shown: the main one's, or the equaliser's or the LO setup's. */
static void background(unsigned id, unsigned x, unsigned y, unsigned w, unsigned h, bool cover)
{
    const struct tft_pic *eq = &ui_pics[ui.screen == SCR_LO ? UI_LO_BG : UI_EQ_BG];
    if (ui.screen && y >= LOW_Y && x < eq->w)
        tft_img(id, x, y, w, h, eq->at + 2u * ((y - eq->y) * eq->w + x), eq->w, cover);
    else
        tft_img(id, x, y, w, h, UI_BG_OFFSET + 2u * (y * TFT_W + x), TFT_W, cover);
}

static void mark(void)
{
    if (ui.sel == marked)
        return;
    if (marked != 0xFF) {
        const uint16_t *m = marks[marked];
        background(S_UNMARK, m[0], m[1], m[2], 1, false);
    }
    const uint16_t *m = marks[ui.sel];
    tft_fill(S_MARK, m[0], m[1], m[2], 1, C_MARK, false);
    marked = ui.sel;
}

static void draw_eq(unsigned b, const struct settings *v)
{
    unsigned y = EQ_Y(b), level = v->eq[b], x = 44;
    tft_fill(S_EQBAR + b, x, y + 2, EQ_STEP * level, 14, C_BAR, false);
    if (level < EQ_MAX)
        tft_fill(S_EQREST + b, x + EQ_STEP * level, y + 2, EQ_STEP * (EQ_MAX - level), 14, C_BAR_OFF, false);
    else
        tft_hide(S_EQREST + b);
    char s[3] = {level >= 10 ? '1' : ' ', (char)('0' + level % 10), 0};
    tft_cells(S_EQV + b, 136, y, 24, UI_F_EQV, UI_F_EQV_EDIT, edited(F_LOW + b) ? TFT_ALL : TFT_NONE, 2, s);
}

/* A value of the LO setup: the frequency (MHz, to the kHz), the output power, the reference. */
static void draw_lo(unsigned b, const struct settings *v)
{
    static const char *const powers[LO_POWERS] = {"-4 dBm", "-1 dBm", "+2 dBm", "+5 dBm"};
    char s[12];
    unsigned inv = edited(F_LO_FREQ + b) ? TFT_ALL : TFT_NONE;
    if (b == 0) {
        uint32_t mhz = v->lo_khz / 1000;
        char *e = put_digits(s, mhz, 4);
        if (mhz < 1000)
            s[0] = ' ';
        *e++ = '.';
        put_digits(e, v->lo_khz % 1000, 3);
        if (inv == TFT_ALL)
            inv = ui.lcur < 4 ? ui.lcur : ui.lcur + 1u; /* the digit under the cursor */
    } else if (b == 1) {
        put_text(s, powers[v->lo_power]);
    } else {
        unsigned mhz = lo_ref_mhz[v->lo_ref];
        put_text(put_digits(s, mhz, mhz >= 100 ? 3 : 2), " MHz");
    }
    tft_cells(S_EQV + b, 56, EQ_Y(b), 100, UI_F_LOV, UI_F_LOV_EDIT, inv, 2, s);
}

static void draw(unsigned part)
{
    const struct settings *v = ui.edit ? &ui.ed : &settings;
    char s[12];
    if (ui.screen && part > P_LOWER && part < P_EQB)
        return; /* the panel's fields: hidden under the equaliser (P_TEXT) */
    switch (part) {
    case P_TEXT:
        if (shown < 0)
            tft_img(S_BG, 0, 0, TFT_W, TFT_H, UI_BG_OFFSET, TFT_W, true);
        if (shown != ui.screen) { /* the other screen over the panel: what was on it goes */
            for (unsigned i = S_MODE; i < S_NEEDLE; i++)
                tft_hide(i);
            for (unsigned i = S_EQBAR; i <= S_MARK; i++)
                tft_hide(i);
            marked = 0xFF;
        }
        shown = ui.screen;
        freq_text(v, freq_mhz, freq_rest);
        return;
    case P_LOWER:
        background(S_LOWER, 0, LOW_Y, ui_pics[UI_EQ_BG].w, TFT_H - LOW_Y, true);
        return;
    case P_MODE:
        pic(S_MODE, (edited(F_MODE) ? UI_MODE_EDIT_0 : UI_MODE_0) + v->mode);
        return;
    case P_STATE:
        pic(S_STATE, ui.state == PANEL_TX ? UI_TX : UI_RX);
        return;
    case P_MHZ: {
        unsigned len = freq_mhz[4] ? 5 : 4;
        tft_cells(S_MHZ, UI_MHZ_X, UI_MHZ_Y, UI_MHZ_LEN, UI_F_MHZ, UI_F_MHZ_CUR, edited(F_FREQ) && ui.cur < 2 ? len - 2 + ui.cur : TFT_NONE,
                  TFT_UP, freq_mhz);
        return;
    }
    case P_QO:
        pic(S_QO, (edited(F_QO) ? UI_QO_EDIT_0 : UI_QO_0) + v->qo100);
        return;
    case P_LED: { /* "277.00": the kHz (the last with its point: 'a' .. 'j') and the 10 Hz digits */
        const char *r = freq_rest;
        char led[6] = {r[0], r[1], (char)('a' + r[2] - '0'), r[4], r[5], 0};
        tft_cells(S_LED, UI_LED_X, UI_LED_Y, UI_LED_CELLS * UI_LED_CELL, UI_F_LED, UI_F_LED_CUR,
                  edited(F_FREQ) && ui.cur >= 2 ? ui.cur - 2u : TFT_NONE, 0, led);
        return;
    }
    case P_WPM:
        if (v->mode == MODE_CWP) {
            put_digits(put_text(s, "WPM "), v->wpm, 2);
            tft_cells(S_WPM, PX + 6, PY + 23, 36, UI_F_INFO, UI_F_INFO_EDIT, edited(F_WPM) ? TFT_ALL : TFT_NONE, 0, s);
        } else { /* the background again */
            background(S_WPM, PX + 6, PY + 23, 36, 11, false);
        }
        return;
    case P_X:
        tft_cells(S_X, PX + 52, PY + 75, 32, UI_F_INFO, UI_F_INFO_EDIT, edited(F_X) ? TFT_ALL : TFT_NONE, 0, v->thermal ? "X ON" : "X OFF");
        return;
    case P_RIT:
        pic(S_RIT, UI_RIT_0 + (v->rx_off_hz != 0));
        return;
    case P_RXOFF:
        offset(S_RXOFF, PX + 32, v->rx_off_hz, F_RXOFF);
        return;
    case P_XIT:
        pic(S_XIT, UI_XIT_0 + (v->tx_off_hz != 0));
        return;
    case P_TXOFF:
        offset(S_TXOFF, PX + 106, v->tx_off_hz, F_TXOFF);
        return;
    case P_VOL:
        put_digits(put_text(s, "VOL "), v->volume, 2);
        tft_cells(S_VOL, PX + 116, PY + 23, 34, UI_F_INFO, UI_F_INFO_EDIT, edited(F_VOL) ? TFT_ALL : TFT_NONE, 2, s);
        return;
    case P_SPAN: {
        unsigned k = spectrum_khz[ui.span];
        char *e = put_text(s, "SPAN ");
        if (k >= 10)
            *e++ = (char)('0' + k / 10);
        *e++ = (char)('0' + k % 10);
        put_text(e, "k");
        tft_cells(S_SPAN, PX + 44, PY + 23, 42, UI_F_INFO, UI_F_INFO_EDIT, edited(F_SPAN) ? TFT_ALL : TFT_NONE, 1, s);
        return;
    }
    case P_LEVEL:
        put_digits(put_text(s, "LVL "), ui.level, 1);
        tft_cells(S_LEVEL, PX + 88, PY + 23, 26, UI_F_INFO, UI_F_INFO_EDIT, edited(F_LEVEL) ? TFT_ALL : TFT_NONE, 1, s);
        return;
    case P_LO:
        pic(S_LO, UI_LO_0 + ui.lo_lock);
        return;
    case P_MARK:
        mark();
        return;
    default:
        if (ui.screen == SCR_EQ)
            draw_eq(part - P_EQB, v);
        else if (ui.screen == SCR_LO)
            draw_lo(part - P_EQB, v);
        return;
    }
}

/* The waterfall: a line from spectrum.c whenever the one before is on the screen. */
static void spectrum(void)
{
    static const uint8_t *line;
    if (line) {
        if (!tft_idle(S_SPEC))
            return;
        spectrum_done();
        line = 0;
    }
    if (shown >= 0 && (line = spectrum_line()))
        tft_spectrum(S_SPEC, line);
}

/* ---- the meter ---- */

static struct {
    float db, pos, vel, peak;
    unsigned ticks, slow, needle;
} meter;

/* log2(x) for x > 0, within 0.005. */
static float log2_approx(float x)
{
    union {
        float f;
        uint32_t u;
    } v = {.f = x};
    float e = (float)((int)(v.u >> 23 & 255) - 127);
    v.u = (v.u & 0x7FFFFFu) | 0x3F800000u;
    return e + (-0.34484843f * v.f + 2.02466578f) * v.f - 0.67487759f;
}

void panel_meter(float level)
{
    if (++meter.ticks < TICK_HZ / 1000 || shown < 0)
        return;
    meter.ticks = 0; /* a millisecond */
    /* dB over the AGC's floor (rx.c: the most gain it gives), an S unit 6 dB; attack 10 ms, decay 250 ms */
    float db = level > 0 ? 6.0206f * log2_approx(level * (3000.0f / 0.35f)) : 0;
    meter.db += (db - meter.db) * (db > meter.db ? 0.095f : 0.004f);
    float d = meter.db < 0 ? 0 : meter.db;
    float target = d <= 54 ? d * (0.6f / 54) : 0.6f + (d - 54) * (0.4f / 60);
    target = target > 1.04f ? 1.04f : target;
    float acc = 520 * (target - meter.pos) - 30 * meter.vel; /* a needle with mass and damping */
    meter.vel += acc * 0.001f;
    meter.pos += meter.vel * 0.001f;
    if (meter.pos < -0.02f) {
        meter.pos = -0.02f;
        meter.vel = 0;
    }
    unsigned p = meter.pos <= 0 ? 0 : (unsigned)(meter.pos * 4096);
    if (p + 24 < meter.needle || p > meter.needle + 24 || (p == 0 && meter.needle)) {
        meter.needle = p;
        tft_needle(S_NEEDLE, p);
    }
    meter.peak = meter.db > meter.peak ? meter.db : meter.peak - 0.012f; /* the reading: the peak, falling 12 dB a second */
    if (++meter.slow == 100) {
        meter.slow = 0;
        float over = meter.peak - 54;
        unsigned i = over > 5 ? 9 + (unsigned)((over + 5) * 0.1f) : meter.peak < 0 ? 0 : (unsigned)(meter.peak * (1.0f / 6));
        if (!ui.screen) /* on the panel, under the equaliser */
            pic(S_SM, UI_S_0 + (i > 15 ? 15 : i > 9 && over <= 5 ? 9 : i));
    }
}
#endif

#if PANEL_TFT != 1
void panel_meter(float level) { (void)level; }
#endif

/* ---- main loop interface ------------------------------------------------------------------------------------------- */

COLD(panel_init) void panel_init(bool sh1106)
{
    static const uint8_t pins[B_N] = {PANEL_K1, PANEL_K2, PANEL_K3, PANEL_ENC_SW};
    input_pin(PANEL_ENC_A);
    input_pin(PANEL_ENC_B);
    for (unsigned i = 0; i < B_N; i++) {
        input_pin(pins[i]);
        ui.b[i].gpio = pins[i];
    }
#if PANEL_TFT
    (void)sh1106;
    tft_init(PANEL_TFT_MOSI, PANEL_TFT_SCK, PANEL_TFT_DC, PANEL_TFT_RST, PANEL_TFT_CS);
    if (tft_picture(PANEL_SPLASH_ADDR))
        ui.wait = SPLASH_TICKS; /* the logo stays while the radio starts; the first screen follows it */
#if PANEL_TFT == 1
    if (tft_ui(PANEL_UI_ADDR, UI_HASH, ui_fonts)) {
        tft_scroll_area(UI_WF_X, UI_SPEC_X - UI_WF_X);
        spectrum_span(ui.span);
    } else {
        tft_fill(S_BG, 0, 0, TFT_W, TFT_H, 0x7800u, false); /* dark red: no pictures in the flash (make flash writes them) */
    }
#endif
#else
    oled_init(PANEL_SDA, PANEL_SCL, sh1106);
#endif
    ui.dirty = true;
}

unsigned panel_tick(uint32_t in, enum panel_state state)
{
    unsigned r = 0;
    int d = encoder(in);
    enum event e = buttons(in);
    if (d || e != E_NONE) {
        if (d) {
            if (ui.edit)
                r |= edit_value(d);
            else
                select_next(d);
        }
        r |= dispatch(e);
        ui.dirty = true;
    }
    if (state != ui.state) {
        ui.state = state;
        ui.dirty = true;
    }
#if PANEL_TFT == 1
    if (ui.lo_lock != (in >> PANEL_LO_LOCK & 1)) {
        ui.lo_lock = in >> PANEL_LO_LOCK & 1;
        ui.dirty = true;
    }
#endif

#if !PANEL_TFT
    if (!oled_present())
        return r;
#endif
    if (ui.wait)
        ui.wait--;
    if (ui.part < PARTS) {
        draw(ui.part++);
    } else if (ui.dirty && !ui.wait) {
        ui.dirty = false;
        ui.wait = REDRAW_TICKS;
        ui.part = 0;
        draw(ui.part++);
    } else {
#if PANEL_TFT
        /* While receiving, core 0 has little to spare: a few microseconds every tick, or a longer step now and then, made the
         * capture miss its banks (rx_debug.py, a run that ended by itself). The screen gets a step every TFT_RX_TICKS ticks. */
        static unsigned poll_wait;
        if (ui.state != PANEL_RX || ++poll_wait >= TFT_RX_TICKS) {
            poll_wait = 0;
#if PANEL_TFT == 1
            spectrum();
#endif
            tft_poll();
        }
#else
        oled_poll(BUS_STEPS);
#endif
    }
    return r;
}
