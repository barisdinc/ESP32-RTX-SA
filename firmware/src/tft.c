/*
 * ILI9341 320x240 or ILI9488 480x320 over SPI, write only (see tft.h).
 *
 * Both take 18-bit colour over SPI, three bytes a pixel (the ILI9488 nothing else). There is no room for a frame buffer, so
 * the screen is a set of slots, boxes of scaled 5x7 text, and a changed slot is sent again whole: its window (column and page
 * address), then its pixels, made from the font as they are sent. tft_poll() fills the SPI buffer (64 bytes: 21 pixels) and starts
 * it; the transfer runs on while the caller's loop goes on (63 bytes at 6.7 MHz: 76 us), and a call that finds the bus busy returns
 * at once. That is about 0.28 Mpixel/s: the whole 320 x 240 screen in 0.3 s, a large digit in about 6 ms. CS is driven by the SPI and
 * goes high between transfers, so the panel finds the start of each byte again whatever happened on the clock line before.
 */
#include "tft.h"

#include "board.h"
#include "font.h"
#include "platform.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/io_mux_reg.h"
#include "soc/soc.h"
#include "soc/spi_reg.h"
#include "soc/system_reg.h"
#include "esp_rom_spiflash.h"

#define SPI 2         /* GP-SPI2 */
#define SPI_DIV 12u   /* SPI clock 80 MHz / SPI_DIV: 6.7 MHz (a 4" module through the N3B panel board worked up to 8, not at 10) */
#if PANEL_TFT == 2
#define MADCTL 0x28u  /* landscape, BGR; 0xE8 turns the picture by 180 degrees, 0x20 / 0xE0 for RGB panels (not yet run on a module) */
#define INVERT 0u     /* 1: the panel shows inverted colours (black as white) without it */
#else
#define MADCTL 0xE0u  /* landscape, RGB: right on the N3B front panel's 2.8" module; 0x20 turns it by 180 degrees, 0xE8 / 0x28 for BGR */
#define INVERT 1u     /* that module shows black as white without display inversion on */
#endif
#define PIXELS 21u    /* a call: 63 of the 64 bytes of the SPI buffer */

struct slot {
    uint16_t x, y, w, h; /* the box; w 0: hidden */
    uint8_t sx, sy, flags, len, inv, pad[3];
    uint32_t fg, bg;
    char text[TFT_TEXT];
};

static unsigned dc_gpio;
static struct slot want[TFT_SLOTS];
static uint32_t dirty; /* slots to send again, a bit each */
static bool clear_pending;
static uint32_t clear_color;

/* The slot being sent: its setup phase (window commands) and the next pixel, with where that is in the text. */
static struct {
    bool busy;
    unsigned phase;
    struct slot s;
    unsigned px, py, row, ci, k, sub, cell;
    bool underline;
    const uint8_t *glyph;
} job;

static void pin(unsigned gpio, bool high)
{
    if (gpio < 32)
        REG(high ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG) = 1u << gpio;
    else
        REG(high ? GPIO_OUT1_W1TS_REG : GPIO_OUT1_W1TC_REG) = 1u << (gpio - 32);
}

static void output(unsigned gpio, unsigned signal, bool high)
{
    pin(gpio, high);
    REG(GPIO_FUNC0_OUT_SEL_CFG_REG + 4 * gpio) = signal | GPIO_FUNC0_OEN_SEL; /* enabled by GPIO_ENABLE, not the peripheral */
    REG(PERIPHS_IO_MUX_GPIO0_U + 4 * gpio) = (PIN_FUNC_GPIO << MCU_SEL_S) | (3u << FUN_DRV_S);
    if (gpio < 32)
        REG(GPIO_ENABLE_W1TS_REG) = 1u << gpio;
    else
        REG(GPIO_ENABLE1_W1TS_REG) = 1u << (gpio - 32);
}

static bool spi_busy(void) { return (REG(SPI_CMD_REG(SPI)) & SPI_USR) != 0; }

/* Starts a transfer of n bytes (1 .. 64) from w, as commands (dc false) or data. */
static void spi_start(bool data, const uint32_t *w, unsigned n)
{
    pin(dc_gpio, data);
    for (unsigned i = 0; i < (n + 3) / 4; i++)
        REG(SPI_W0_REG(SPI) + 4 * i) = w[i];
    REG(SPI_MS_DLEN_REG(SPI)) = 8 * n - 1;
    REG(SPI_CMD_REG(SPI)) = SPI_UPDATE;
    while (REG(SPI_CMD_REG(SPI)) & SPI_UPDATE) {
    }
    REG(SPI_CMD_REG(SPI)) = SPI_USR;
}

/* Blocking, for the start-up: a command and its parameters. */
static void command(uint8_t c, const uint8_t *p, unsigned n)
{
    uint32_t w[4] = {c};
    spi_start(false, w, 1);
    while (spi_busy()) {
    }
    if (!n)
        return;
    uint8_t *b = (uint8_t *)w;
    for (unsigned i = 0; i < n; i++)
        b[i] = p[i];
    spi_start(true, w, n);
    while (spi_busy()) {
    }
}

void tft_init(unsigned mosi, unsigned sck, unsigned dc, unsigned rst, unsigned cs)
{
    dc_gpio = dc;
    REG(SYSTEM_PERIP_CLK_EN0_REG) |= SYSTEM_SPI2_CLK_EN;
    REG(SYSTEM_PERIP_RST_EN0_REG) |= SYSTEM_SPI2_RST;
    REG(SYSTEM_PERIP_RST_EN0_REG) &= ~SYSTEM_SPI2_RST;
    REG(SPI_CLK_GATE_REG(SPI)) = SPI_CLK_EN | SPI_MST_CLK_ACTIVE | SPI_MST_CLK_SEL; /* the 80 MHz PLL clock */
    unsigned n = SPI_DIV - 1;
    REG(SPI_CLOCK_REG(SPI)) = n << SPI_CLKCNT_N_S | ((n + 1) / 2 - 1) << SPI_CLKCNT_H_S | n << SPI_CLKCNT_L_S;
    REG(SPI_SLAVE_REG(SPI)) = 0;
    REG(SPI_CTRL_REG(SPI)) = 0;  /* most significant bit first */
    REG(SPI_USER1_REG(SPI)) = 0;
    REG(SPI_USER_REG(SPI)) = SPI_USR_MOSI | SPI_CS_SETUP | SPI_CS_HOLD; /* mode 0, data only */
    REG(SPI_MISC_REG(SPI)) = SPI_CS1_DIS | SPI_CS2_DIS | SPI_CS3_DIS | SPI_CS4_DIS | SPI_CS5_DIS; /* CS0 only */
    REG(SPI_DMA_CONF_REG(SPI)) = 0;

    output(mosi, FSPID_OUT_IDX, false);
    output(sck, FSPICLK_OUT_IDX, false);
    output(dc, SIG_GPIO_OUT_IDX, true);
    output(cs, FSPICS0_OUT_IDX, true); /* high between transfers: a clock glitch cannot shift the bytes for good */
    output(rst, SIG_GPIO_OUT_IDX, false);
    delay_us(10000);
    pin(rst, true);
    delay_us(120000);

    static const struct {
        uint8_t c, n, p[15];
    } init[] = {
        {0x01, 0, {0}},                                                                                       /* software reset */
#if PANEL_TFT == 2 /* ILI9488 (TFT_eSPI) */
        {0xE0, 15, {0x00, 0x03, 0x09, 0x08, 0x16, 0x0A, 0x3F, 0x78, 0x4C, 0x09, 0x0A, 0x08, 0x16, 0x1A, 0x0F}}, /* gamma + */
        {0xE1, 15, {0x00, 0x16, 0x19, 0x03, 0x0F, 0x05, 0x32, 0x45, 0x46, 0x04, 0x0E, 0x0D, 0x35, 0x37, 0x0F}}, /* gamma - */
        {0xC0, 2, {0x17, 0x15}},                                                                              /* power 1 */
        {0xC1, 1, {0x41}},                                                                                    /* power 2 */
        {0xC5, 3, {0x00, 0x12, 0x80}},                                                                        /* VCOM */
        {0x36, 1, {MADCTL}},                                                                                  /* orientation */
        {0x3A, 1, {0x66}},                                                                                    /* 18 bits a pixel */
        {0xB0, 1, {0x00}},                                                                                    /* interface */
        {0xB1, 1, {0xA0}},                                                                                    /* 60 Hz */
        {0xB4, 1, {0x02}},                                                                                    /* inversion */
        {0xB6, 3, {0x02, 0x02, 0x3B}},                                                                        /* function */
        {0xB7, 1, {0xC6}},                                                                                    /* entry mode */
        {0xF7, 4, {0xA9, 0x51, 0x2C, 0x82}},                                                                  /* adjust */
#else /* ILI9341 (Adafruit / TFT_eSPI) */
        {0xEF, 3, {0x03, 0x80, 0x02}},
        {0xCF, 3, {0x00, 0xC1, 0x30}},                                                                        /* power B */
        {0xED, 4, {0x64, 0x03, 0x12, 0x81}},                                                                  /* power on sequence */
        {0xE8, 3, {0x85, 0x00, 0x78}},                                                                        /* driver timing A */
        {0xCB, 5, {0x39, 0x2C, 0x00, 0x34, 0x02}},                                                            /* power A */
        {0xF7, 1, {0x20}},                                                                                    /* pump ratio */
        {0xEA, 2, {0x00, 0x00}},                                                                              /* driver timing B */
        {0xC0, 1, {0x23}},                                                                                    /* power 1 */
        {0xC1, 1, {0x10}},                                                                                    /* power 2 */
        {0xC5, 2, {0x3E, 0x28}},                                                                              /* VCOM 1 */
        {0xC7, 1, {0x86}},                                                                                    /* VCOM 2 */
        {0x36, 1, {MADCTL}},                                                                                  /* orientation */
        {0x3A, 1, {0x66}},                                                                                    /* 18 bits a pixel */
        {0xB1, 2, {0x00, 0x18}},                                                                              /* 79 Hz */
        {0xB6, 3, {0x08, 0x82, 0x27}},                                                                        /* function: 320 lines */
        {0xF2, 1, {0x00}},                                                                                    /* 3 gamma off */
        {0x26, 1, {0x01}},                                                                                    /* gamma curve */
        {0xE0, 15, {0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00}}, /* gamma + */
        {0xE1, 15, {0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F}}, /* gamma - */
#endif
        {INVERT ? 0x21 : 0x20, 0, {0}},                                                                       /* inversion */
        {0x11, 0, {0}},                                                                                       /* sleep out */
        {0x29, 0, {0}},                                                                                       /* display on */
    };
    for (unsigned i = 0; i < sizeof(init) / sizeof(init[0]); i++) {
        command(init[i].c, init[i].p, init[i].n);
        if (init[i].c == 0x01 || init[i].c == 0x11)
            delay_us(150000);
    }
}

uint32_t rom_Cache_Suspend_ICache(void);
void Cache_Resume_ICache(uint32_t autoload);
uint32_t rom_Cache_Suspend_DCache(void);
void Cache_Resume_DCache(uint32_t autoload);

static bool flash_read(uint32_t address, uint32_t *to, unsigned n)
{
    uint32_t i = rom_Cache_Suspend_ICache(), d = rom_Cache_Suspend_DCache();
    bool ok = esp_rom_spiflash_read(address, to, n) == ESP_ROM_SPIFLASH_RESULT_OK;
    Cache_Resume_DCache(d);
    Cache_Resume_ICache(i);
    return ok;
}

bool tft_picture(uint32_t address)
{
    uint32_t row[TFT_W * 3 / 4]; /* one row of pixels, 3 bytes each */
    if (!flash_read(address, row, 8) || row[0] != 0x784C5053u /* "SPLx" */ || row[1] != (TFT_W | (uint32_t)TFT_H << 16))
        return false;
    const uint8_t w0[4] = {0, 0, (TFT_W - 1) >> 8, (TFT_W - 1) & 255}, w1[4] = {0, 0, (TFT_H - 1) >> 8, (TFT_H - 1) & 255};
    command(0x2A, w0, 4);
    command(0x2B, w1, 4);
    command(0x2C, 0, 0);
    for (unsigned y = 0; y < TFT_H; y++) {
        if (!flash_read(address + 8 + y * sizeof(row), row, sizeof(row)))
            return false;
        const uint8_t *p = (const uint8_t *)row;
        for (unsigned at = 0; at < sizeof(row); at += 3 * PIXELS) {
            uint32_t w[16];
            uint8_t *b = (uint8_t *)w;
            unsigned n = sizeof(row) - at < 3 * PIXELS ? sizeof(row) - at : 3 * PIXELS;
            for (unsigned i = 0; i < n; i++)
                b[i] = p[at + i];
            spi_start(true, w, n);
            while (spi_busy()) {
            }
        }
    }
    return true;
}

void tft_text(unsigned id, unsigned x, unsigned y, unsigned len, const char *s, unsigned sx, unsigned sy, uint32_t fg, uint32_t bg,
              unsigned flags, unsigned inv)
{
    if (id >= TFT_SLOTS)
        return;
    struct slot n;
    uint32_t *a = (uint32_t *)&n, *b = (uint32_t *)&want[id];
    for (unsigned i = 0; i < sizeof(n) / 4; i++)
        a[i] = 0;
    n.x = (uint16_t)x;
    n.y = (uint16_t)y;
    n.w = (uint16_t)(len * (flags & TFT_NARROW ? 3 : 6) * sx);
    n.h = (uint16_t)(7 * sy + 6);
    n.sx = (uint8_t)sx;
    n.sy = (uint8_t)sy;
    n.flags = (uint8_t)flags;
    n.len = (uint8_t)len;
    n.inv = (uint8_t)inv;
    n.fg = fg;
    n.bg = bg;
    for (unsigned i = 0; i < len && i < TFT_TEXT; i++)
        n.text[i] = *s ? *s++ : ' ';
    unsigned i = 0;
    while (i < sizeof(n) / 4 && a[i] == b[i])
        i++;
    if (i == sizeof(n) / 4)
        return;
    want[id] = n;
    dirty |= 1u << id;
}

void tft_clear(uint32_t color)
{
    for (unsigned i = 0; i < TFT_SLOTS; i++)
        want[i].w = 0;
    dirty = 0;
    clear_pending = true;
    clear_color = color;
    job.busy = false; /* a slot half sent is covered by the clear */
}

/* The text row and character state at the start of pixel row job.py. */
static void row_start(void)
{
    const struct slot *s = &job.s;
    unsigned g = 7u * s->sy;
    job.px = job.ci = job.k = job.sub = 0;
    job.row = job.py < g ? job.py / s->sy : 7;
    job.underline = job.py >= g + 3 && (s->flags & TFT_UNDERLINE);
    job.glyph = font_glyph(s->len ? s->text[0] : ' ');
}

static bool next_job(void)
{
    if (clear_pending) {
        clear_pending = false;
        struct slot *s = &job.s;
        *s = (struct slot){.w = TFT_W, .h = TFT_H, .sx = 1, .sy = 1, .inv = TFT_NONE, .fg = clear_color, .bg = clear_color};
    } else {
        unsigned i = 0;
        while (dirty && !(dirty & 1u << i))
            i++;
        if (!dirty)
            return false;
        dirty &= ~(1u << i);
        job.s = want[i]; /* a hidden slot (w 0) is never dirty: tft_text sets w */
    }
    job.busy = true;
    job.phase = 0;
    job.py = 0;
    job.cell = job.s.flags & TFT_NARROW ? 3 : 6;
    row_start();
    return true;
}

bool tft_poll(void)
{
    if (spi_busy())
        return true;
    if (!job.busy && !next_job())
        return false;
    uint32_t w[16];
    uint8_t *b = (uint8_t *)w;
    const struct slot *s = &job.s;
    switch (job.phase++) {
    case 0:
    case 2:
    case 4: /* column address, page address, memory write */
        w[0] = job.phase == 1 ? 0x2A : job.phase == 3 ? 0x2B : 0x2C;
        spi_start(false, w, 1);
        return true;
    case 1:
    case 3: {
        unsigned a = job.phase == 2 ? s->x : s->y, e = a + (job.phase == 2 ? s->w : s->h) - 1;
        b[0] = (uint8_t)(a >> 8);
        b[1] = (uint8_t)a;
        b[2] = (uint8_t)(e >> 8);
        b[3] = (uint8_t)e;
        spi_start(true, w, 4);
        return true;
    }
    default:
        job.phase = 5;
        break;
    }
    unsigned n = 0;
    while (n < PIXELS && job.py < s->h) {
        bool on;
        if (job.row < 7) {
            unsigned col = job.cell == 3 ? job.k + 1 : job.k;
            on = job.ci < s->len && col < 5 && (job.glyph[col] >> job.row & 1);
        } else {
            on = job.underline;
        }
        bool swap = (s->flags & TFT_INVERT) || job.ci == s->inv;
        uint32_t c = on != swap ? s->fg : s->bg;
        *b++ = (uint8_t)(c >> 16);
        *b++ = (uint8_t)(c >> 8);
        *b++ = (uint8_t)c;
        n++;
        if (++job.px == s->w) {
            job.py++;
            row_start();
        } else if (++job.sub == s->sx) {
            job.sub = 0;
            if (++job.k == job.cell) {
                job.k = 0;
                if (++job.ci < s->len)
                    job.glyph = font_glyph(s->text[job.ci]);
            }
        }
    }
    spi_start(true, w, 3 * n);
    if (job.py >= s->h)
        job.busy = false;
    return true;
}
