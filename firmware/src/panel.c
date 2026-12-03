/* Front panel: fields, encoder, buttons and the screen (see panel.h). */
#include "panel.h"

#include "board.h"
#include "oled.h"
#include "settings.h"
#include "soc/io_mux_reg.h"
#include "soc/gpio_reg.h"

#define TICK_HZ 40000u
#define DEBOUNCE_TICKS (TICK_HZ / 50)      /* 20 ms */
#define LONG_TICKS (TICK_HZ * 8 / 10)       /* K2 held 0.8 s: cancel */
#define REDRAW_TICKS (TICK_HZ / 20)         /* at most 20 screens a second */
#define BUS_STEPS 4u                        /* I2C steps a tick, about 7 us */
#define ENC_TRANSITIONS 4                   /* quadrature transitions per detent: 4 (most EC11), 2 (half-step types) */
#define ENC_DIR 1                           /* -1 if the encoder turns the wrong way */

enum field { F_MODE, F_FREQ, F_PWR, F_WPM, F_CQ, F_OLED, F_N };
enum event { E_NONE, E_NEXT, E_PREV, E_OK, E_CANCEL };
enum button_index { B_K1, B_K2, B_K3, B_SW, B_N };

static const char *const mode_names[MODE_COUNT] = {"CW", "USB", "LSB", "AM", "FM"};
static const uint32_t digit_hz[] = {10000000, 1000000, 100000, 10000, 1000, 100, 10}; /* the frequency cursor positions */
static const uint8_t digit_char[] = {2, 3, 5, 6, 7, 9, 10};                           /* ... and their characters in "2400.277.00" */
#define DIGITS (sizeof(digit_hz) / sizeof(digit_hz[0]))

struct button {
    uint8_t gpio;
    bool down, used;
    uint32_t count, held;
};

static struct {
    bool edit, dirty;
    uint8_t sel, cur;
    struct settings ed; /* the values being edited */
    uint32_t old_hz;    /* the frequency before the edit, for a cancel */
    unsigned enc_state;
    int enc_acc;
    unsigned part, wait; /* drawing: the next part (PARTS: none), ticks to the next redraw */
    enum panel_state state;
    int temperature_c;
    struct button b[B_N];
} ui = {.sel = F_FREQ, .cur = 5, .part = 5};

#define PARTS 5u

/* ---- input --------------------------------------------------------------------------------------------------------- */

static void input_pin(unsigned gpio)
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
    case F_PWR:
        e->atten_db = (uint8_t)clamp(e->atten_db - d, 0, ATTEN_MAX_DB); /* clockwise: more power */
        return 0;
    case F_WPM:
        e->wpm = (uint8_t)clamp(e->wpm + d, WPM_MIN, WPM_MAX);
        return 0;
    case F_OLED:
        e->sh1106 ^= d & 1;
        return 0;
    }
    return 0;
}

static unsigned cancel(void)
{
    ui.edit = false;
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
            if (ui.sel == F_CQ)
                return PANEL_SEND_CQ;
            ui.ed = settings;
            ui.old_hz = settings.dial_hz;
            ui.edit = true;
            return 0;
        }
        if (ui.ed.sh1106 != settings.sh1106)
            oled_set_sh1106(ui.ed.sh1106);
        settings = ui.ed;
        ui.edit = false;
        return PANEL_SAVE | PANEL_TUNE;
    case E_NEXT:
        if (!ui.edit)
            ui.sel = (uint8_t)((ui.sel + 1) % F_N);
        else if (ui.sel == F_FREQ && ui.cur + 1u < DIGITS)
            ui.cur++;
        return 0;
    case E_PREV:
        if (!ui.edit)
            ui.sel = (uint8_t)((ui.sel + F_N - 1) % F_N);
        else if (ui.sel == F_FREQ)
            ui.cur = ui.cur ? ui.cur - 1 : 0;
        else
            return cancel();
        return 0;
    case E_CANCEL:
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

/*
 *   USB                STBY     mode; TX or CQ inverted while sending
 *   ----------------------------
 *   2400.277.00                 frequency, twice the size; the digit under the cursor inverted while edited
 *
 *   PWR -3dB         WPM 15
 *   SEND CQ          SH1106     the display type
 *   43C                         chip temperature at the start of the last transmission
 *
 * One part a tick, so that no tick runs over.
 */
static void draw(unsigned part)
{
    const struct settings *v = ui.edit ? &ui.ed : &settings;
    char s[16], *e;
    switch (part) {
    case 0:
        oled_clear(0);
        oled_clear(1);
        field(0, 0, mode_names[v->mode], F_MODE);
        oled_text(0, 104, ui.state == PANEL_TX ? " TX " : ui.state == PANEL_CQ ? " CQ " : "STBY");
        if (ui.state != PANEL_STANDBY)
            oled_invert(0, 103, 128);
        oled_line(1, 0, 128, 0x08);
        break;
    case 1: {
        oled_clear(2);
        oled_clear(3);
        oled_clear(4);
        e = put_digits(s, v->dial_hz / 1000000, 4);
        *e++ = '.';
        e = put_digits(e, v->dial_hz / 1000 % 1000, 3);
        *e++ = '.';
        put_digits(e, v->dial_hz % 1000 / 10, 2);
        unsigned at[12], x = 7;
        for (unsigned n = 0; s[n]; n++) {
            char c[2] = {s[n], 0};
            at[n] = x;
            x = oled_big(2, x, c);
        }
        if (ui.sel == F_FREQ) {
            oled_line(4, at[0], x - 2, 0x02);
            if (ui.edit) {
                unsigned d = at[digit_char[ui.cur]];
                oled_invert(2, d - 1, d + 11);
                oled_invert(3, d - 1, d + 11);
            }
        }
        break;
    }
    case 2:
        oled_clear(5);
        e = put_text(s, "PWR ");
        if (v->atten_db) {
            *e++ = '-';
            e = put_digits(e, v->atten_db, v->atten_db >= 10 ? 2 : 1);
        } else {
            e = put_text(e, "0");
        }
        put_text(e, "dB");
        field(5, 0, s, F_PWR);
        put_digits(put_text(s, "WPM "), v->wpm, 2);
        field(5, 84, s, F_WPM);
        break;
    case 3:
        oled_clear(6);
        field(6, 0, "SEND CQ", F_CQ);
        field(6, 84, v->sh1106 ? "SH1106" : "SSD1306", F_OLED);
        break;
    case 4:
        oled_clear(7);
        if (ui.temperature_c > -100) {
            e = put_digits(s, (uint32_t)clamp(ui.temperature_c, 0, 99), 2);
            put_text(e, "C");
            oled_text(7, 0, s);
        }
        if (ui.edit)
            oled_text(7, 74, "K3:SAVE");
        break;
    }
}

/* ---- main loop interface ------------------------------------------------------------------------------------------- */

void panel_init(void)
{
    static const uint8_t pins[B_N] = {PANEL_K1, PANEL_K2, PANEL_K3, PANEL_ENC_SW};
    input_pin(PANEL_ENC_A);
    input_pin(PANEL_ENC_B);
    for (unsigned i = 0; i < B_N; i++) {
        input_pin(pins[i]);
        ui.b[i].gpio = pins[i];
    }
    oled_init(PANEL_SDA, PANEL_SCL, settings.sh1106);
    ui.temperature_c = -1000;
    ui.dirty = true;
}

unsigned panel_tick(uint32_t in, enum panel_state state, int temperature_c)
{
    unsigned r = 0;
    int d = encoder(in);
    enum event e = buttons(in);
    if (d || e != E_NONE) {
        if (d) {
            if (ui.edit)
                r |= edit_value(d);
            else
                ui.sel = (uint8_t)(((int)ui.sel + d % F_N + F_N) % F_N);
        }
        r |= dispatch(e);
        ui.dirty = true;
    }
    if (state != ui.state || temperature_c != ui.temperature_c) {
        ui.state = state;
        ui.temperature_c = temperature_c;
        ui.dirty = true;
    }

    if (!oled_present())
        return r;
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
        oled_poll(BUS_STEPS);
    }
    return r;
}
