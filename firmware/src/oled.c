/*
 * SSD1306 or SH1106 128x64 over bit-banged I2C (address 0x3C or 0x3D, open drain on the GPIOs' pull-ups and those of the module).
 * Both controllers are driven in page addressing mode, the only one the SH1106 has; the SH1106 has 132 columns of RAM and shows
 * columns 2 .. 129, so its picture starts at column 2 (oled_set_sh1106).
 *
 * After a drawing call the frame buffer is compared with what the display shows, one page per call of oled_poll(), and a changed page
 * goes out as two transactions (its address,
 * then its 128 bytes). oled_poll() advances the bus by a few steps (a bit is three) 2 us apart, so it fits in what the caller's loop has
 * left: at 40 kHz and 4 steps a tick (7 us) the bus runs at about 50 kbit/s and a page takes about 25 ms.
 */
#include "oled.h"

#include "board.h"
#include "platform.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/io_mux_reg.h"

#define START 0x100
#define STOP 0x200
#define STEP_CYCLES 480u /* 2 us between two steps: time for the pull-ups to raise a released line */

static unsigned sda, scl, column_offset, address; /* address: 8-bit write address, 0 without a display */
static uint8_t frame[8][128] __attribute__((aligned(4))), shown[8][128] __attribute__((aligned(4)));
static uint16_t queue[136];
static unsigned queue_length, queue_index, phase;
static unsigned scan, clean = 8; /* the page compared next, and how many in a row were found unchanged */

/* Open drain: low = output enabled (the output value is 0), high = released. */
static void line(unsigned gpio, bool high)
{
    REG(high ? GPIO_ENABLE_W1TC_REG : GPIO_ENABLE_W1TS_REG) = 1u << gpio;
}

/* One step of the current entry: start (4), 8 data bits and the acknowledge (3 each: data, clock high, clock low), stop (3). */
static void step(void)
{
    unsigned e = queue[queue_index], p = phase++, n = (e & START ? 4 : 0) + 27 + (e & STOP ? 3 : 0);
    if (e & START) {
        if (p < 4) {
            line(p == 0 ? sda : p == 1 ? scl : p == 2 ? sda : scl, p < 2);
            goto done;
        }
        p -= 4;
    }
    if (p < 27) {
        unsigned bit = p / 3;
        if (p % 3 == 0)
            line(sda, bit == 8 || (e >> (7 - bit)) & 1); /* the acknowledge is not read: the bus is released for it */
        else
            line(scl, p % 3 == 1);
        goto done;
    }
    p -= 27;
    line(p == 1 ? scl : sda, p > 0);
done:
    if (phase == n) {
        phase = 0;
        queue_index++;
    }
}

static void begin(unsigned n)
{
    queue_length = n;
    queue_index = phase = 0;
}

/* Compares one page (after a drawing call) and queues it as two transactions if it changed; false if there was nothing to send. */
static bool next_page(void)
{
    if (clean >= 8)
        return false;
    unsigned page = scan;
    scan = (scan + 1) & 7;
    const uint32_t *a = (const uint32_t *)frame[page], *b = (const uint32_t *)shown[page];
    unsigned x = 0;
    while (x < 32 && a[x] == b[x])
        x++;
    if (x == 32) {
        clean++;
        return false;
    }
    clean = 0;
    uint16_t *q = queue;
    *q++ = START | address;
    *q++ = 0x00; /* commands follow */
    *q++ = 0xB0 | page;
    *q++ = column_offset & 15;
    *q++ = STOP | 0x10 | column_offset >> 4;
    *q++ = START | address;
    *q++ = 0x40; /* data follow */
    for (x = 0; x < 128; x++)
        *q++ = shown[page][x] = frame[page][x];
    q[-1] |= STOP;
    begin((unsigned)(q - queue));
    return true;
}

bool oled_poll(unsigned phases)
{
    if (!address)
        return false;
    for (unsigned i = 0; i < phases; i++) {
        if (queue_index == queue_length && !next_page())
            return false;
        if (i) {
            uint32_t t = cpu_cycles();
            while (cpu_cycles() - t < STEP_CYCLES) {
            }
        }
        step();
    }
    return true;
}

/* Blocking, for the start-up: one transaction at about 100 kHz; true if every byte was acknowledged. */
static bool send_blocking(unsigned n)
{
    bool ack = true;
    begin(n);
    while (queue_index < queue_length) {
        unsigned before = queue_index;
        step();
        delay_us(5);
        /* the acknowledge is read while its clock is high, i.e. after data step 25 (8 bits of 3 steps, then release and clock high) */
        if (before == queue_index && phase - 1 - (queue[before] & START ? 4 : 0) == 25 && (REG(GPIO_IN_REG) >> sda & 1))
            ack = false;
    }
    return ack;
}

static unsigned queue_commands(const uint8_t *c, unsigned n)
{
    uint16_t *q = queue;
    *q++ = START | address;
    *q++ = 0x00;
    for (unsigned i = 0; i < n; i++)
        *q++ = c[i];
    q[-1] |= STOP;
    return (unsigned)(q - queue);
}

bool oled_init(unsigned sda_gpio, unsigned scl_gpio, bool sh1106)
{
    static const uint8_t init[] = {
        0xAE,       /* display off */
        0xD5, 0x80, /* clock */
        0xA8, 0x3F, /* 64 rows */
        0xD3, 0x00, /* no vertical offset */
        0x40,       /* start line 0 */
        0x8D, 0x14, /* charge pump on (SSD1306; the SH1106 takes it as a no-op) */
        0x20, 0x02, /* page addressing (SSD1306; the SH1106 has no other) */
        0xA1, 0xC8, /* column 127 at the left edge, rows from the top: the usual orientation of the modules */
        0xDA, 0x12, /* COM pins */
        0x81, 0xCF, /* contrast */
        0xD9, 0xF1, /* precharge */
        0xDB, 0x40, /* VCOMH */
        0xA4, 0xA6, /* show the RAM, not inverted */
        0x2E,       /* no scrolling */
        0xAF,       /* display on */
    };
    sda = sda_gpio;
    scl = scl_gpio;
    column_offset = sh1106 ? 2 : 0;
    REG(GPIO_OUT_W1TC_REG) = (1u << sda) | (1u << scl);
    line(sda, true);
    line(scl, true);
    REG(GPIO_FUNC0_OUT_SEL_CFG_REG + 4 * sda) = SIG_GPIO_OUT_IDX;
    REG(GPIO_FUNC0_OUT_SEL_CFG_REG + 4 * scl) = SIG_GPIO_OUT_IDX;
    REG(PERIPHS_IO_MUX_GPIO0_U + 4 * sda) = (PIN_FUNC_GPIO << MCU_SEL_S) | FUN_IE | FUN_PU;
    REG(PERIPHS_IO_MUX_GPIO0_U + 4 * scl) = (PIN_FUNC_GPIO << MCU_SEL_S) | FUN_IE | FUN_PU;
    delay_us(1000);
    for (unsigned i = 0; i < 9; i++) { /* frees a display left in the middle of a byte by a reset */
        line(scl, false);
        delay_us(5);
        line(scl, true);
        delay_us(5);
    }
    line(sda, false);
    delay_us(5);
    line(sda, true); /* stop */
    delay_us(5);

    static const uint8_t probe[] = {0x3C, 0x3D};
    for (unsigned i = 0; i < sizeof(probe); i++) {
        address = probe[i] << 1;
        if (send_blocking(queue_commands(init, sizeof(init))))
            break;
        address = 0;
    }
    if (!address)
        return false;

    for (unsigned page = 0; page < 8; page++) { /* blank all 132 columns (an SSD1306 wraps and blanks its first 4 again) */
        const uint8_t at[] = {(uint8_t)(0xB0 | page), 0x00, 0x10};
        send_blocking(queue_commands(at, sizeof(at)));
        uint16_t *q = queue;
        *q++ = START | address;
        *q++ = 0x40;
        for (unsigned x = 0; x < 132; x++)
            *q++ = 0;
        q[-1] |= STOP;
        send_blocking((unsigned)(q - queue));
    }
    oled_set_sh1106(sh1106);
    return true;
}

void oled_set_sh1106(bool sh1106)
{
    column_offset = sh1106 ? 2 : 0;
    for (unsigned i = 0; i < 8; i++) /* every page is sent again */
        shown[i][0] = ~frame[i][0];
    clean = 0;
}

bool oled_present(void) { return address != 0; }

/* ---- drawing ---------------------------------------------------------------------------------------------------- */

/* 5x7, column bytes with the top row in bit 0. */
static const uint8_t font[][5] = {
    [' ' - ' '] = {0x00, 0x00, 0x00, 0x00, 0x00},
    ['+' - ' '] = {0x08, 0x08, 0x3E, 0x08, 0x08},
    ['-' - ' '] = {0x08, 0x08, 0x08, 0x08, 0x08},
    ['.' - ' '] = {0x00, 0x60, 0x60, 0x00, 0x00},
    [':' - ' '] = {0x00, 0x36, 0x36, 0x00, 0x00},
    ['0' - ' '] = {0x3E, 0x51, 0x49, 0x45, 0x3E},
    ['1' - ' '] = {0x00, 0x42, 0x7F, 0x40, 0x00},
    ['2' - ' '] = {0x42, 0x61, 0x51, 0x49, 0x46},
    ['3' - ' '] = {0x21, 0x41, 0x45, 0x4B, 0x31},
    ['4' - ' '] = {0x18, 0x14, 0x12, 0x7F, 0x10},
    ['5' - ' '] = {0x27, 0x45, 0x45, 0x45, 0x39},
    ['6' - ' '] = {0x3C, 0x4A, 0x49, 0x49, 0x30},
    ['7' - ' '] = {0x01, 0x71, 0x09, 0x05, 0x03},
    ['8' - ' '] = {0x36, 0x49, 0x49, 0x49, 0x36},
    ['9' - ' '] = {0x06, 0x49, 0x49, 0x29, 0x1E},
    ['A' - ' '] = {0x7E, 0x11, 0x11, 0x11, 0x7E},
    ['B' - ' '] = {0x7F, 0x49, 0x49, 0x49, 0x36},
    ['C' - ' '] = {0x3E, 0x41, 0x41, 0x41, 0x22},
    ['D' - ' '] = {0x7F, 0x41, 0x41, 0x22, 0x1C},
    ['E' - ' '] = {0x7F, 0x49, 0x49, 0x49, 0x41},
    ['F' - ' '] = {0x7F, 0x09, 0x09, 0x09, 0x01},
    ['G' - ' '] = {0x3E, 0x41, 0x49, 0x49, 0x7A},
    ['H' - ' '] = {0x7F, 0x08, 0x08, 0x08, 0x7F},
    ['I' - ' '] = {0x00, 0x41, 0x7F, 0x41, 0x00},
    ['J' - ' '] = {0x20, 0x40, 0x41, 0x3F, 0x01},
    ['K' - ' '] = {0x7F, 0x08, 0x14, 0x22, 0x41},
    ['L' - ' '] = {0x7F, 0x40, 0x40, 0x40, 0x40},
    ['M' - ' '] = {0x7F, 0x02, 0x0C, 0x02, 0x7F},
    ['N' - ' '] = {0x7F, 0x04, 0x08, 0x10, 0x7F},
    ['O' - ' '] = {0x3E, 0x41, 0x41, 0x41, 0x3E},
    ['P' - ' '] = {0x7F, 0x09, 0x09, 0x09, 0x06},
    ['Q' - ' '] = {0x3E, 0x41, 0x51, 0x21, 0x5E},
    ['R' - ' '] = {0x7F, 0x09, 0x19, 0x29, 0x46},
    ['S' - ' '] = {0x46, 0x49, 0x49, 0x49, 0x31},
    ['T' - ' '] = {0x01, 0x01, 0x7F, 0x01, 0x01},
    ['U' - ' '] = {0x3F, 0x40, 0x40, 0x40, 0x3F},
    ['V' - ' '] = {0x1F, 0x20, 0x40, 0x20, 0x1F},
    ['W' - ' '] = {0x3F, 0x40, 0x38, 0x40, 0x3F},
    ['X' - ' '] = {0x63, 0x14, 0x08, 0x14, 0x63},
    ['Y' - ' '] = {0x07, 0x08, 0x70, 0x08, 0x07},
    ['Z' - ' '] = {0x61, 0x51, 0x49, 0x45, 0x43},
    ['d' - ' '] = {0x38, 0x44, 0x44, 0x48, 0x7F},
    ['k' - ' '] = {0x7F, 0x10, 0x28, 0x44, 0x00},
    ['z' - ' '] = {0x44, 0x64, 0x54, 0x4C, 0x44},
};

static const uint8_t *glyph(char c)
{
    unsigned i = (unsigned)(c - ' ');
    return i < sizeof(font) / sizeof(font[0]) ? font[i] : font[0];
}

void oled_clear(unsigned page)
{
    uint32_t *p = (uint32_t *)frame[page];
    for (unsigned i = 0; i < 32; i++)
        p[i] = 0;
    clean = 0;
}

void oled_text(unsigned page, unsigned x, const char *s)
{
    clean = 0;
    for (; *s && x + 5 <= 128; s++, x += 6)
        for (unsigned k = 0; k < 5; k++)
            frame[page][x + k] = glyph(*s)[k];
}

unsigned oled_big(unsigned page, unsigned x, const char *s)
{
    static const uint8_t twice[16] = {0x00, 0x03, 0x0C, 0x0F, 0x30, 0x33, 0x3C, 0x3F, 0xC0, 0xC3, 0xCC, 0xCF, 0xF0, 0xF3, 0xFC, 0xFF};
    clean = 0;
    for (; *s; s++) {
        const uint8_t *g = glyph(*s);
        unsigned first = 0, last = 4;
        if (*s == '.') /* a narrow point */
            first = last = 1;
        for (unsigned k = first; k <= last && x + 2 <= 128; k++, x += 2) {
            frame[page][x] = frame[page][x + 1] = twice[g[k] & 15];
            frame[page + 1][x] = frame[page + 1][x + 1] = twice[g[k] >> 4];
        }
        x += 2;
    }
    return x;
}

void oled_scaled_column(unsigned y, unsigned x, char c, unsigned k, unsigned sx, unsigned sy)
{
    clean = 0;
    unsigned bits = c == '.' ? (k == 1 ? 0x40 : 0) : glyph(c)[k]; /* a square point on the baseline */
    uint32_t col[2] = {0, 0}; /* the column's 64 screen rows */
    for (unsigned r = 0, row = y; r < 7; r++)
        for (unsigned t = 0; t < sy; t++, row++)
            if (bits >> r & 1)
                col[row >> 5] |= 1u << (row & 31);
    for (unsigned p = y / 8; p <= (y + 7 * sy - 1) / 8; p++) {
        uint8_t b = (uint8_t)(col[p >> 2] >> (8 * (p & 3)));
        for (unsigned i = 0; i < sx && x + i < 128; i++)
            frame[p][x + i] |= b;
    }
}

unsigned oled_scaled(unsigned y, unsigned x, const char *s, unsigned sx, unsigned sy)
{
    for (; *s; s++) {
        unsigned first = *s == '.' ? 1 : 0, last = *s == '.' ? 1 : 4; /* a point is one column */
        for (unsigned k = first; k <= last; k++, x += sx)
            oled_scaled_column(y, x, *s, k, sx, sy);
        x += sx;
    }
    return x < 128 ? x : 128;
}

void oled_invert(unsigned page, unsigned x0, unsigned x1)
{
    clean = 0;
    for (unsigned x = x0; x < x1 && x < 128; x++)
        frame[page][x] = (uint8_t)~frame[page][x];
}

void oled_line(unsigned page, unsigned x0, unsigned x1, uint8_t bits)
{
    clean = 0;
    for (unsigned x = x0; x < x1 && x < 128; x++)
        frame[page][x] |= bits;
}
