/*
 * ILI9341 320x240 over SPI (the N3B front panel's module): the pins and settings of the ESP32-RTX-SA firmware
 * (firmware/src/panel.h, tft.c), with 16-bit colour and DMA.
 *
 * The module through the N3B header works up to 8 MHz (10 MHz loses commands), so a full screen (150 KB) takes 0.15 s: the demo
 * sends only the parts that change.
 */
#include "lcd.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PIN_MOSI 8
#define PIN_SCK 9
#define PIN_DC 13
#define PIN_RST 14
#define PIN_CS 21
#define SPI_HZ 8000000
#define MADCTL 0xE0 /* landscape, RGB, the right way up on the N3B panel */
#define CHUNK (LCD_W * 24 * 2) /* bytes a DMA transfer: 24 rows */

static spi_device_handle_t dev;
static uint16_t *dma; /* a bounce buffer for lcd_rect() */

static void IRAM_ATTR pre_cb(spi_transaction_t *t) { gpio_set_level(PIN_DC, (int)(intptr_t)t->user); }

static void send(int dc, const void *data, size_t n)
{
    if (!n)
        return;
    spi_transaction_t t = {.length = 8 * n, .tx_buffer = data, .user = (void *)(intptr_t)dc};
    ESP_ERROR_CHECK(spi_device_polling_transmit(dev, &t));
}

static void command(uint8_t c, const uint8_t *p, size_t n)
{
    send(0, &c, 1);
    if (n) {
        uint8_t b[16];
        memcpy(b, p, n);
        send(1, b, n);
    }
}

static void window(int x0, int y0, int x1, int y1)
{
    uint8_t a[4] = {x0 >> 8, x0 & 255, (x1 - 1) >> 8, (x1 - 1) & 255};
    uint8_t b[4] = {y0 >> 8, y0 & 255, (y1 - 1) >> 8, (y1 - 1) & 255};
    command(0x2A, a, 4);
    command(0x2B, b, 4);
    command(0x2C, NULL, 0);
}

/* Large data: queued DMA transfers, all waited for. */
static void pixels(const void *data, size_t n)
{
    const uint8_t *p = data;
    spi_transaction_t t[2];
    int queued = 0;
    for (size_t at = 0; at < n; at += CHUNK) {
        spi_transaction_t *x = &t[queued & 1];
        if (queued >= 2) {
            spi_transaction_t *done;
            ESP_ERROR_CHECK(spi_device_get_trans_result(dev, &done, portMAX_DELAY));
        }
        *x = (spi_transaction_t){.length = 8 * (n - at < CHUNK ? n - at : CHUNK), .tx_buffer = p + at, .user = (void *)1};
        ESP_ERROR_CHECK(spi_device_queue_trans(dev, x, portMAX_DELAY));
        queued++;
    }
    for (int i = 0; i < (queued < 2 ? queued : 2); i++) {
        spi_transaction_t *done;
        ESP_ERROR_CHECK(spi_device_get_trans_result(dev, &done, portMAX_DELAY));
    }
}

void lcd_init(void)
{
    gpio_config_t io = {.pin_bit_mask = (1ull << PIN_DC) | (1ull << PIN_RST), .mode = GPIO_MODE_OUTPUT};
    gpio_config(&io);
    spi_bus_config_t bus = {.mosi_io_num = PIN_MOSI, .miso_io_num = -1, .sclk_io_num = PIN_SCK, .quadwp_io_num = -1,
                            .quadhd_io_num = -1, .max_transfer_sz = CHUNK};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t cfg = {.clock_speed_hz = SPI_HZ, .mode = 0, .spics_io_num = PIN_CS, .queue_size = 4,
                                         .pre_cb = pre_cb};
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &cfg, &dev));
    dma = heap_caps_malloc(CHUNK, MALLOC_CAP_DMA);

    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    static const struct {
        uint8_t c, n, p[15];
    } init[] = {
        {0x01, 0, {0}},
        {0xEF, 3, {0x03, 0x80, 0x02}},
        {0xCF, 3, {0x00, 0xC1, 0x30}},
        {0xED, 4, {0x64, 0x03, 0x12, 0x81}},
        {0xE8, 3, {0x85, 0x00, 0x78}},
        {0xCB, 5, {0x39, 0x2C, 0x00, 0x34, 0x02}},
        {0xF7, 1, {0x20}},
        {0xEA, 2, {0x00, 0x00}},
        {0xC0, 1, {0x23}},
        {0xC1, 1, {0x10}},
        {0xC5, 2, {0x3E, 0x28}},
        {0xC7, 1, {0x86}},
        {0x36, 1, {MADCTL}},
        {0x3A, 1, {0x55}}, /* 16 bits a pixel */
        {0xB1, 2, {0x00, 0x18}},
        {0xB6, 3, {0x08, 0x82, 0x27}},
        {0xF2, 1, {0x00}},
        {0x26, 1, {0x01}},
        {0xE0, 15, {0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00}},
        {0xE1, 15, {0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F}},
        {0x21, 0, {0}}, /* inversion on: this module shows black as white without it */
        {0x11, 0, {0}},
        {0x29, 0, {0}},
    };
    for (size_t i = 0; i < sizeof(init) / sizeof(init[0]); i++) {
        command(init[i].c, init[i].p, init[i].n);
        if (init[i].c == 0x01 || init[i].c == 0x11)
            vTaskDelay(pdMS_TO_TICKS(150));
    }
}

void lcd_rows(const uint16_t *fb, int y0, int y1)
{
    window(0, y0, LCD_W, y1);
    pixels(fb + y0 * LCD_W, (size_t)(y1 - y0) * LCD_W * 2);
}

void lcd_rect(const uint16_t *fb, int x0, int y0, int x1, int y1)
{
    if (x0 == 0 && x1 == LCD_W) {
        lcd_rows(fb, y0, y1);
        return;
    }
    window(x0, y0, x1, y1);
    int w = x1 - x0, rows = CHUNK / (2 * w);
    for (int y = y0; y < y1; y += rows) {
        int n = y1 - y < rows ? y1 - y : rows;
        for (int r = 0; r < n; r++)
            memcpy(dma + r * w, fb + (y + r) * LCD_W + x0, 2 * w);
        pixels(dma, (size_t)n * w * 2);
    }
}
