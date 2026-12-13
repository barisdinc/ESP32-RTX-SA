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
#define MADCTL 0xE8u  /* landscape, BGR: right on the N3B front panel's 2.8" module (test pictures); 0x28 turns it by 180 degrees */
#define INVERT 0u     /* inversion on shows that module's tones the wrong way round */
#endif
#ifndef TFT_GENERIC
#define TFT_GENERIC 0 /* 1: only the commands every such controller knows, its own defaults for power and gamma */
#endif
#define PIXELS 21u    /* a call: 63 of the 64 bytes of the SPI buffer */

static unsigned dc_gpio;

#if PANEL_TFT != 1
struct slot {
    uint16_t x, y, w, h; /* the box; w 0: hidden */
    uint8_t sx, sy, flags, len, inv, pad[3];
    uint32_t fg, bg;
    char text[TFT_TEXT];
};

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
#endif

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

COLD(tft_init) void tft_init(unsigned mosi, unsigned sck, unsigned dc, unsigned rst, unsigned cs)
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
#else /* ILI9341 (Adafruit / TFT_eSPI); with only the commands every such controller knows (GENERIC), its own defaults for the rest */
#if !TFT_GENERIC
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
#endif
        {0x36, 1, {MADCTL}},                                                                                  /* orientation */
        {0x3A, 1, {PANEL_TFT == 1 ? 0x55 : 0x66}}, /* 16 bits a pixel for the picture screen, 18 otherwise */
#if !TFT_GENERIC
        {0xB1, 2, {0x00, 0x18}},                                                                              /* 79 Hz */
        {0xB6, 3, {0x08, 0x82, 0x27}},                                                                        /* function: 320 lines */
        {0xF2, 1, {0x00}},                                                                                    /* 3 gamma off */
        {0x26, 1, {0x01}},                                                                                    /* gamma curve */
        {0xE0, 15, {0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00}}, /* gamma + */
        {0xE1, 15, {0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F}}, /* gamma - */
#endif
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

COLD(flash_read) static bool flash_read(uint32_t address, uint32_t *to, unsigned n)
{
    uint32_t i = rom_Cache_Suspend_ICache(), d = rom_Cache_Suspend_DCache();
    bool ok = esp_rom_spiflash_read(address, to, n) == ESP_ROM_SPIFLASH_RESULT_OK;
    Cache_Resume_DCache(d);
    Cache_Resume_ICache(i);
    return ok;
}

COLD(tft_picture) bool tft_picture(uint32_t address)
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
#if PANEL_TFT == 1 /* RGB565, high byte first */
            for (unsigned i = 0; i < n; i += 3) {
                unsigned v = (p[at + i] & 0xF8u) << 8 | (p[at + i + 1] & 0xFCu) << 3 | p[at + i + 2] >> 3;
                b[2 * i / 3] = (uint8_t)(v >> 8);
                b[2 * i / 3 + 1] = (uint8_t)v;
            }
            n = 2 * n / 3;
#else
            for (unsigned i = 0; i < n; i++)
                b[i] = p[at + i];
#endif
            spi_start(true, w, n);
            while (spi_busy()) {
            }
        }
    }
    return true;
}

#if PANEL_TFT != 1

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

#else /* PANEL_TFT == 1 */

/*
 * The ILI9341 screen of pictures (tft.h). Everything it shows is read from the flash while it is sent: the pictures that
 * tools/ui/uigen.c draws on the PC (ui.bin, at the address given to tft_ui()), cut into runs of up to 21 pixels. A run is read
 * through SPI1's registers, not through the cache and not with the ROM's routines (neither may run while the receiver captures):
 * started by one call of tft_poll() and sent by a later one, never while SPI2 is sending.
 */
#include "fastmath.h"
#include "soc/spi_mem_reg.h"

#define NONE 0xFFFFFFFFu
#define RUN 16u /* pixels a transfer: 32 bytes of RGB565 */
#define BG_STRIDE TFT_W

enum kind { K_NONE, K_IMG, K_FILL, K_CELLS, K_NEEDLE, K_SPEC };
#define COVER 0x80u /* in kind: what is drawn later over its box is drawn again after it */

struct slot {
    uint16_t x, y, w, h;
    uint8_t kind, len, font, alt; /* cells: the font, and the one for character inv (TFT_ALL: every character) */
    uint8_t inv, align;
    uint16_t stride;              /* IMG: of the picture, in pixels */
    uint32_t a;                   /* IMG: offset in ui.bin; FILL: colour (RGB565); NEEDLE: position, 1/4096 of the scale;
                                   * SPEC: the scroll (VSCRSADD) */
    char text[TFT_CELLS];
};

static struct slot want[TFT_SLOTS];
static uint32_t dirty;
static unsigned last = TFT_SLOTS - 1; /* the slot sent last: the next is looked for after it, so that none waits for ever */
static const struct tft_font *fonts;

/* The slot being sent: its window (the slot's box, or one row of the needle), the next pixel, and a run being read. */
static struct {
    bool busy, scan; /* scan: the needle's next row is still being looked for (needle_row()) */
    uint8_t prep;    /* steps of preparation left, one a call (prepare()): cells: characters to look up; needle: segments */
    uint8_t sub;     /* SPEC: 0 the spectrum, 1 the waterfall's column */
    uint8_t phase, id, n; /* n: pixels of the run being read from the flash, 0: none */
    struct slot s;
    uint16_t x, y, w, h, px, py;
    uint16_t pad, tw; /* cells: blank columns before the text, the text's width */
    uint8_t gw[TFT_CELLS];
    uint32_t go[TFT_CELLS];
} job;

/* ---- the flash, through SPI1 ---------------------------------------------------------------------------------------- */

static uint32_t fl_base, fl_ctrl, fl_user, fl_user1, fl_user2;
static bool fl_busy;

static void fl_start(uint32_t offset, unsigned bytes)
{
    REG(SPI_MEM_CTRL_REG(1)) = fl_ctrl & ~(SPI_MEM_FREAD_QIO | SPI_MEM_FREAD_DIO | SPI_MEM_FREAD_QUAD | SPI_MEM_FREAD_DUAL |
                                           SPI_MEM_FCMD_DUAL | SPI_MEM_FCMD_QUAD);
    REG(SPI_MEM_USER_REG(1)) = SPI_MEM_USR_COMMAND | SPI_MEM_USR_ADDR | SPI_MEM_USR_MISO | SPI_MEM_USR_DUMMY;
    REG(SPI_MEM_USER1_REG(1)) = 23u << SPI_MEM_USR_ADDR_BITLEN_S | 7u << SPI_MEM_USR_DUMMY_CYCLELEN_S;
    REG(SPI_MEM_USER2_REG(1)) = 7u << SPI_MEM_USR_COMMAND_BITLEN_S | 0x0Bu; /* fast read, one line */
    REG(SPI_MEM_ADDR_REG(1)) = fl_base + offset;
    REG(SPI_MEM_MISO_DLEN_REG(1)) = 8 * bytes - 1;
    REG(SPI_MEM_CMD_REG(1)) = SPI_MEM_USR;
    fl_busy = true;
}

/* True once no read is out; SPI1 is then as the ROM left it (settings.c uses the ROM's routines), the data still in its buffer. */
static bool fl_ready(void)
{
    if (!fl_busy)
        return true;
    if (REG(SPI_MEM_CMD_REG(1)) & SPI_MEM_USR)
        return false;
    REG(SPI_MEM_CTRL_REG(1)) = fl_ctrl;
    REG(SPI_MEM_USER_REG(1)) = fl_user;
    REG(SPI_MEM_USER1_REG(1)) = fl_user1;
    REG(SPI_MEM_USER2_REG(1)) = fl_user2;
    fl_busy = false;
    return true;
}

void tft_flash_release(void)
{
    while (!fl_ready()) {
    }
}

/* ---- the needle --------------------------------------------------------------------------------------------------- */

/* As drawn by uigen.c: the pivot below the window, the scale +-34 degrees, the needle from radius 52 to 118, its shadow 2.5 and 3
 * pixels off; it stays inside the window and goes under the hood at the bottom. */
#define PIV_X 81.0f
#define PIV_Y 150.0f
#define WIN_X0 6
#define WIN_Y0 6
#define WIN_X1 156
#define WIN_Y1 100
#define HOOD_X0 54
#define HOOD_X1 108
#define HOOD_Y0 88

struct seg {
    float ax, ay, dx, dy, il2, slope, y0, y1;
};
static struct seg nd[4]; /* new needle, its shadow, the old needle, its shadow */
static int needle_drawn = -1; /* the position on the screen, -1: none */
static uint16_t row_next;     /* the needle's next row */

static void segment(struct seg *g, int pos, float ox, float oy)
{
    float a = ((float)pos * (2.0f / 4096) - 1) * (34 * FM_PI / 180), s = sin_approx(a), c = cos_approx(a);
    g->ax = PIV_X + 52 * s + ox;
    g->ay = PIV_Y - 52 * c + oy;
    g->dx = 66 * s;
    g->dy = -66 * c;
    g->il2 = recipf(g->dx * g->dx + g->dy * g->dy);
    g->slope = g->dx * recipf(-g->dy) * -1; /* x per row, going down */
    g->y0 = g->ay + g->dy - 3;
    g->y1 = g->ay + 3;
}

/* Coverage (0 .. 1) of the pixel centre px, py by segment g of width 2 * half, anti-aliased over a pixel. */
static float coverage(const struct seg *g, float px, float py, float half)
{
    float x = px - g->ax, y = py - g->ay, t = (x * g->dx + y * g->dy) * g->il2;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    x -= t * g->dx;
    y -= t * g->dy;
    float d2 = x * x + y * y, d = (d2 > 1e-6f ? d2 * rsqrtf(d2) : 0) - half + 0.5f;
    return d <= 0 ? 1 : d >= 1 ? 0 : 1 - d;
}

/* The next row of the needle's box that the old or the new needle crosses: its window; false when none is left. A few rows a
 * call (a call of tft_poll() must stay short): true with job.scan set when the next call is to look further. */
#define SCAN_ROWS 4u
static bool needle_row(void)
{
    unsigned segs = needle_drawn < 0 ? 2 : 4, end = row_next + SCAN_ROWS;
    job.scan = false;
    for (; row_next < WIN_Y1; row_next++) {
        if (row_next >= end) {
            job.scan = true;
            return true;
        }
        float y = row_next + 0.5f, lo = 1e9f, hi = -1e9f;
        for (unsigned i = 0; i < segs; i++) {
            const struct seg *g = &nd[i];
            if (y < g->y0 || y > g->y1)
                continue;
            float x = g->ax + (y - g->ay) * g->slope;
            lo = x - 4 < lo ? x - 4 : lo;
            hi = x + 4 > hi ? x + 4 : hi;
        }
        int x0 = lo < WIN_X0 ? WIN_X0 : (int)lo, x1 = hi >= WIN_X1 ? WIN_X1 : (int)hi + 1;
        if (x1 > x0) {
            job.x = (uint16_t)x0;
            job.w = (uint16_t)(x1 - x0);
            job.y = row_next++;
            job.h = 1;
            job.px = job.py = 0;
            job.phase = 0;
            return true;
        }
    }
    return false;
}


/* Whether pixel centre px, py can be touched by segment g: within its rows and a few pixels across (the coverage is costly). */
static bool near(const struct seg *g, float px, float py)
{
    float d = px - g->ax - (py - g->ay) * g->slope;
    return py >= g->y0 && py <= g->y1 && d > -3.5f && d < 3.5f;
}

/* One pixel (RGB565) over the background: the shadow, then the needle (both under the hood). */
static unsigned needle_pixel(unsigned x, unsigned y, unsigned v)
{
    if (x >= HOOD_X0 && x < HOOD_X1 && y >= HOOD_Y0)
        return v;
    float px = x + 0.5f, py = y + 0.5f;
    bool shadow = near(&nd[1], px, py), needle = near(&nd[0], px, py);
    if (!shadow && !needle)
        return v;
    int r = (v >> 8) & 0xF8, g = (v >> 3) & 0xFC, b = (v << 3) & 0xF8, a;
    if (shadow) {
        a = (int)(70 * coverage(&nd[1], px, py, 1.1f));
        r += (60 - r) * a >> 8;
        g += (30 - g) * a >> 8;
        b += (0 - b) * a >> 8;
    }
    if (needle) {
        a = (int)(255 * coverage(&nd[0], px, py, 0.9f));
        r += (12 - r) * a >> 8;
        g += (10 - g) * a >> 8;
        b += (8 - b) * a >> 8;
    }
    return (unsigned)(r & 0xF8) << 8 | (unsigned)(g & 0xFC) << 3 | (unsigned)b >> 3;
}

/* ---- slots -------------------------------------------------------------------------------------------------------- */

static void set(unsigned id, const struct slot *n)
{
    if (id >= TFT_SLOTS)
        return;
    const uint32_t *a = (const uint32_t *)n;
    uint32_t *b = (uint32_t *)&want[id];
    unsigned i = 0;
    while (i < sizeof(*n) / 4 && a[i] == b[i])
        i++;
    if (i == sizeof(*n) / 4)
        return;
    want[id] = *n;
    dirty |= 1u << id;
}

static void box(struct slot *n, unsigned kind, unsigned x, unsigned y, unsigned w, unsigned h)
{
    uint32_t *p = (uint32_t *)n;
    for (unsigned i = 0; i < sizeof(*n) / 4; i++)
        p[i] = 0;
    n->kind = (uint8_t)kind;
    n->x = (uint16_t)x;
    n->y = (uint16_t)y;
    n->w = (uint16_t)w;
    n->h = (uint16_t)h;
}

COLD(tft_ui) bool tft_ui(uint32_t address, uint32_t hash, const struct tft_font *f)
{
    uint32_t head[2];
    if (!flash_read(address, head, sizeof(head)) || head[0] != 0x31304955u /* "UI01" */ || head[1] != hash)
        return false;
    fl_base = address;
    fonts = f;
    fl_ctrl = REG(SPI_MEM_CTRL_REG(1));
    fl_user = REG(SPI_MEM_USER_REG(1));
    fl_user1 = REG(SPI_MEM_USER1_REG(1));
    fl_user2 = REG(SPI_MEM_USER2_REG(1));
    return true;
}

void tft_img(unsigned id, unsigned x, unsigned y, unsigned w, unsigned h, uint32_t at, unsigned stride, bool cover)
{
    struct slot n;
    box(&n, K_IMG | (cover ? COVER : 0), x, y, w, h);
    n.a = at;
    n.stride = (uint16_t)stride;
    set(id, &n);
}

void tft_fill(unsigned id, unsigned x, unsigned y, unsigned w, unsigned h, uint16_t rgb565, bool cover)
{
    struct slot n;
    box(&n, K_FILL | (cover ? COVER : 0), x, y, w, h);
    n.a = rgb565;
    set(id, &n);
}

void tft_cells(unsigned id, unsigned x, unsigned y, unsigned w, unsigned font, unsigned alt, unsigned inv, unsigned align,
               const char *s)
{
    struct slot n;
    if (align == TFT_UP)
        box(&n, K_CELLS, x, y, fonts[font].h, w); /* w: the length of the column */
    else
        box(&n, K_CELLS, x, y, w, fonts[font].h);
    n.font = (uint8_t)font;
    n.alt = (uint8_t)alt;
    n.inv = (uint8_t)inv;
    n.align = (uint8_t)align;
    while (*s && n.len < TFT_CELLS)
        n.text[n.len++] = *s++;
    set(id, &n);
}

void tft_needle(unsigned id, unsigned pos)
{
    struct slot n;
    box(&n, K_NEEDLE, 0, 0, 1, 1);
    n.a = pos;
    set(id, &n);
}

void tft_hide(unsigned id)
{
    if (id >= TFT_SLOTS)
        return;
    want[id].kind = K_NONE;
    want[id].w = 0;
    dirty &= ~(1u << id);
}

/* ---- the waterfall and the spectrum --------------------------------------------------------------------------------- */

/*
 * The panel scrolls lines of its frame memory: across this landscape screen, columns. With MADCTL 0xE8 (MY set) column x is line
 * 319 - x (SCROLL_FLIP 1); 0 if it is line x. The scrolled area: lines TFA .. TFA + VSA - 1; line TFA of the screen shows the
 * memory's line VSP (TFA + k), the next ones follow it, wrapping within the area.
 */
#ifndef SCROLL_FLIP
#define SCROLL_FLIP 1
#endif
#define SPEC_BG 0x0841u   /* the spectrum's background, RGB565 */
#define SPEC_GRID 0x2945u /* a tenth of the span */
#define SPEC_DIAL 0x3D1Bu /* the dial */
#define SPEC_FILL 0x122Bu /* under the trace: dark teal */
#define SPEC_TRACE 0xE6AFu /* the trace: pale yellow, a little dim */

static struct {
    uint16_t tfa, vsa, k, x;   /* the area; the scroll; the spectrum's first column */
    const uint8_t *line;
    uint16_t pal[64];          /* waterfall colours, RGB565 with its bytes swapped (as sent) */
} wf;

COLD(tft_scroll_area) void tft_scroll_area(unsigned x, unsigned w)
{
    unsigned bfa;
#if SCROLL_FLIP
    wf.tfa = (uint16_t)(TFT_W - x - w);
    bfa = x;
#else
    wf.tfa = (uint16_t)x;
    bfa = TFT_W - x - w;
#endif
    wf.vsa = (uint16_t)w;
    wf.k = 0;
    wf.x = (uint16_t)(x + w);
    const uint8_t def[6] = {wf.tfa >> 8, wf.tfa & 255, wf.vsa >> 8, wf.vsa & 255, bfa >> 8, bfa & 255};
    const uint8_t sa[2] = {wf.tfa >> 8, wf.tfa & 255};
    command(0x33, def, 6);
    command(0x37, sa, 2);
    /* dark blue, blue, cyan, yellow, red, white: a piecewise straight line through these, 64 steps */
    static const uint8_t keys[6][3] = {{2, 4, 18}, {10, 30, 120}, {20, 170, 200}, {240, 220, 40}, {240, 50, 20}, {255, 240, 230}};
    for (unsigned i = 0; i < 64; i++) {
        unsigned seg = i * 5 / 64, f = i * 5 % 64; /* between key seg and seg + 1, f / 64 of the way */
        unsigned c[3];
        for (unsigned j = 0; j < 3; j++)
            c[j] = (keys[seg][j] * (64 - f) + keys[seg + 1][j] * f) / 64;
        unsigned v = (c[0] & 0xF8u) << 8 | (c[1] & 0xFCu) << 3 | c[2] >> 3;
        wf.pal[i] = (uint16_t)(v >> 8 | (v & 255) << 8);
    }
}

#define SWAP(v) ((uint16_t)((v) >> 8 | ((v) & 255) << 8))

/* The next pixels of a SPEC slot, 32 a call: a row of the spectrum (sub 0: its bar from the left edge over the background, a
 * tenth of the span dotted, the dial a line; the bar's end a trace that joins the rows next to it), then the waterfall's column
 * (sub 1). Kept cheap: it runs on core 0 while receiving. */
static void spec_run(void)
{
    uint32_t w[16];
    uint16_t *h = (uint16_t *)w;
    const uint8_t *line = wf.line;
    unsigned total = (unsigned)job.w * job.h, i = job.px, n = total - i < 32 ? total - i : 32;
    _Static_assert(TFT_SPEC_W == 32, "a call: a row of the spectrum, or up to 32 pixels of the column");
    if (job.sub) {
        for (unsigned k = 0; k < n; k++)
            h[k] = wf.pal[line[i + k] >> 2];
    } else {
        unsigned r = i / TFT_SPEC_W, len = line[r] / (256 / TFT_SPEC_W) + 1u, lo = len;
        unsigned up = r ? line[r - 1] / (256 / TFT_SPEC_W) + 1u : len, down = r + 1 < TFT_H ? line[r + 1] / (256 / TFT_SPEC_W) + 1u : len;
        lo = up < lo ? up : lo;
        lo = down < lo ? down : lo;
        lo = lo > 2 ? lo - 2 : 0; /* the trace: from the lowest neighbour (or 2 pixels) to the end */
        uint16_t bg = r == TFT_H / 2 ? SWAP(SPEC_DIAL) : SWAP(SPEC_BG), dot = r % (TFT_H / 10) == 0 ? SWAP(SPEC_GRID) : bg;
        for (unsigned c = 0; c < TFT_SPEC_W; c++)
            h[c] = c >= len ? (c & 1 ? dot : bg) : c >= lo ? SWAP(SPEC_TRACE) : SWAP(SPEC_FILL);
    }
    spi_start(true, w, 2 * n);
    job.px = (uint16_t)(job.px + n);
    if (job.px < total)
        return;
    job.px = 0;
    if (job.sub) {
        job.phase = 10; /* the scroll next */
        return;
    }
    /* the column: the memory line the newest one is shown from */
    unsigned mem = SCROLL_FLIP ? job.s.a - wf.tfa : (job.s.a - wf.tfa + wf.vsa - 1) % wf.vsa;
    job.sub = 1;
    job.x = (uint16_t)(SCROLL_FLIP ? TFT_W - 1 - wf.tfa - mem : wf.tfa + mem);
    job.w = 1;
    job.phase = 0;
}

void tft_spectrum(unsigned id, const uint8_t *line)
{
    if (!wf.vsa || id >= TFT_SLOTS)
        return;
    /* the content moves left: towards higher memory lines (FLIP) or lower ones */
    wf.k = (uint16_t)(SCROLL_FLIP ? (wf.k + wf.vsa - 1) % wf.vsa : (wf.k + 1) % wf.vsa);
    wf.line = line;
    struct slot n;
    box(&n, K_SPEC, wf.x, 0, TFT_SPEC_W, TFT_H);
    n.a = wf.tfa + wf.k;
    set(id, &n);
}

bool tft_idle(unsigned id) { return !(dirty >> id & 1) && !(job.busy && job.id == id); }

/* A cell font's character c: its width, and its offset in ui.bin; width 0 if the font has no such character. */
static unsigned glyph(const struct tft_font *f, char c, uint32_t *at)
{
    uint32_t o = f->at;
    for (unsigned i = 0; f->chars[i]; i++) {
        if (f->chars[i] == c) {
            *at = o;
            return f->w[i];
        }
        o += 2u * f->w[i] * f->h;
    }
    return 0;
}

static bool next_job(void)
{
    if (!dirty)
        return false;
    unsigned i = last;
    do
        i = (i + 1) % TFT_SLOTS;
    while (!(dirty & 1u << i));
    dirty &= ~(1u << i);
    last = i;
    job.s = want[i];
    job.id = (uint8_t)i;
    job.busy = true;
    job.scan = false;
    job.n = 0;
    job.x = job.s.x;
    job.y = job.s.y;
    job.w = job.s.w;
    job.h = job.s.h;
    job.px = job.py = 0;
    job.phase = 0;
    unsigned kind = job.s.kind & ~COVER;
    job.prep = 0;
    job.tw = 0;
    job.sub = 0;
    if (kind == K_CELLS) {
        job.prep = job.s.len;
    } else if (kind == K_NEEDLE) {
        nd[2] = nd[0];
        nd[3] = nd[1];
        job.prep = 2;
    }
    return true;
}

/* One step of a slot's preparation, so that no call of tft_poll() runs long: a character of a cells slot (its picture looked up),
 * or a segment of the needle (the needle, then its shadow; then its rows are looked for). */
static void prepare(void)
{
    const struct slot *s = &job.s;
    if ((s->kind & ~COVER) == K_CELLS) {
        unsigned c = s->len - job.prep, f = s->inv == TFT_ALL || s->inv == c ? s->alt : s->font;
        job.gw[c] = (uint8_t)glyph(&fonts[f], s->text[c], &job.go[c]);
        job.tw = (uint16_t)(job.tw + job.gw[c]);
        if (--job.prep)
            return;
        unsigned len = s->align == TFT_UP ? job.h : job.w, tw = job.tw > len ? len : job.tw;
        job.tw = (uint16_t)tw;
        job.pad = (uint16_t)(s->align == 1 || s->align == TFT_UP ? (len - tw) / 2 : s->align == 2 ? len - tw : 0);
        return;
    }
    int pos = (int)s->a;
    if (job.prep-- == 2) {
        segment(&nd[0], pos, 0, 0);
        return;
    }
    segment(&nd[1], pos, 2.5f, 3);
    float top = nd[0].y0 < nd[2].y0 || needle_drawn < 0 ? nd[0].y0 : nd[2].y0;
    row_next = (uint16_t)(top < WIN_Y0 ? WIN_Y0 : top);
    job.scan = true; /* the rows next */
}

/* The run at the next pixel: its length, and where it is in ui.bin (NONE: a flat colour, *color). */
static unsigned run(uint32_t *at, uint16_t *color)
{
    const struct slot *s = &job.s;
    unsigned left = job.w - job.px, n = left < RUN ? left : RUN;
    *at = NONE;
    switch (s->kind & ~COVER) {
    case K_IMG:
        *at = s->a + 2u * ((uint32_t)job.py * s->stride + job.px);
        return n;
    case K_FILL:
        *color = (uint16_t)s->a;
        return n;
    case K_NEEDLE:
        *at = UI_BG_OFFSET + 2u * ((uint32_t)job.y * BG_STRIDE + job.x + job.px);
        return n < 2 ? n : 2; /* each pixel is computed: short runs keep a call short */
    default: { /* cells */
        unsigned x = job.px;
        *color = fonts[s->font].bg;
        if (s->align == TFT_UP) { /* a column read upwards: the first character at the bottom, each stored turned (w h wide) */
            unsigned y = job.h - 1u - job.py;
            if (y < job.pad || y - job.pad >= job.tw)
                return n;
            y -= job.pad;
            for (unsigned c = 0;; c++) {
                if (y < job.gw[c]) {
                    *at = job.go[c] + 2u * ((uint32_t)(job.gw[c] - 1u - y) * job.w + x);
                    return n;
                }
                y -= job.gw[c];
            }
        }
        if (x < job.pad)
            return job.pad - x < n ? job.pad - x : n;
        x -= job.pad;
        if (x >= job.tw)
            return n;
        for (unsigned c = 0; c < s->len; c++) {
            if (x < job.gw[c]) {
                unsigned g = job.gw[c] - x;
                *at = job.go[c] + 2u * ((uint32_t)job.py * job.gw[c] + x);
                return g < n ? g : n;
            }
            x -= job.gw[c];
        }
        return n;
    }
    }
}

/* After a slot: what it covered is drawn again over it. */
static void done(void)
{
    job.busy = false;
    const struct slot *s = &job.s;
    if ((s->kind & ~COVER) == K_NEEDLE) {
        needle_drawn = (int)s->a;
        return;
    }
    if (!(s->kind & COVER))
        return;
    for (unsigned i = 0; i < TFT_SLOTS; i++) {
        const struct slot *o = &want[i];
        if (i == job.id || o->kind == K_NONE || (o->kind & COVER)) /* not another background: they would take turns for ever */
            continue;
        if (o->kind == K_NEEDLE) {
            if (s->y < WIN_Y1 && s->x < WIN_X1) {
                needle_drawn = -1;
                dirty |= 1u << i;
            }
        } else if (o->x < s->x + s->w && s->x < o->x + o->w && o->y < s->y + s->h && s->y < o->y + o->h) {
            dirty |= 1u << i;
        }
    }
}

static void advance(unsigned n)
{
    job.px = (uint16_t)(job.px + n);
    if (job.px < job.w)
        return;
    job.px = 0;
    if (++job.py < job.h)
        return;
    if ((job.s.kind & ~COVER) == K_NEEDLE && needle_row())
        return;
    done();
}

/* Sends n pixels (RGB565, high byte first, as in ui.bin): of the run read from the flash (the needle's computed over it), or of a
 * flat colour. */
static void emit(unsigned n, bool flash, uint16_t color)
{
    uint32_t w[16];
    bool needle = (job.s.kind & ~COVER) == K_NEEDLE;
    for (unsigned i = 0; i < (n + 1) / 2; i++) {
        uint32_t word = flash ? REG(SPI_MEM_W0_REG(1) + 4 * i) : (uint32_t)(color >> 8 | (color & 0xFF) << 8) * 0x10001u;
        if (needle) {
            unsigned x = job.x + job.px + 2 * i, a = needle_pixel(x, job.y, (word & 0xFF) << 8 | (word >> 8 & 0xFF)),
                     b = needle_pixel(x + 1, job.y, (word >> 8 & 0xFF00) | word >> 24);
            word = a >> 8 | (a & 0xFF) << 8 | (b >> 8) << 16 | (b & 0xFF) << 24;
        }
        w[i] = word;
    }
    spi_start(true, w, 2 * n);
    advance(n);
}

bool tft_poll(void)
{
    if (spi_busy())
        return true;
    if (!job.busy && !next_job())
        return false;
    if (!job.busy)
        return true;
    if (job.prep) {
        prepare();
        return true;
    }
    if (job.scan) {
        if (!needle_row())
            done();
        return true;
    }
    uint32_t w[2];
    uint8_t *b = (uint8_t *)w;
    switch (job.phase) {
    case 0:
    case 2:
    case 4: /* column address, page address, memory write */
        w[0] = job.phase == 0 ? 0x2A : job.phase == 2 ? 0x2B : 0x2C;
        spi_start(false, w, 1);
        job.phase++;
        return true;
    case 1:
    case 3: {
        unsigned a = job.phase == 1 ? job.x : job.y, e = a + (job.phase == 1 ? job.w : job.h) - 1;
        b[0] = (uint8_t)(a >> 8);
        b[1] = (uint8_t)a;
        b[2] = (uint8_t)(e >> 8);
        b[3] = (uint8_t)e;
        spi_start(true, w, 4);
        job.phase++;
        return true;
    }
    case 10: /* SPEC: the scroll */
        w[0] = 0x37;
        spi_start(false, w, 1);
        job.phase++;
        return true;
    case 11:
        b[0] = (uint8_t)(job.s.a >> 8);
        b[1] = (uint8_t)job.s.a;
        spi_start(true, w, 2);
        done();
        return true;
    }
    if ((job.s.kind & ~COVER) == K_SPEC) {
        spec_run();
        return true;
    }
    if (job.n) { /* a run is being read */
        if (!fl_ready())
            return true;
        unsigned n = job.n;
        job.n = 0;
        emit(n, true, 0);
    } else {
        uint32_t at;
        uint16_t c = 0;
        unsigned n = run(&at, &c);
        if (at != NONE) {
            fl_start(at, 2 * n);
            job.n = (uint8_t)n;
            return true;
        }
        emit(n, false, c);
    }
    return true;
}


#endif
