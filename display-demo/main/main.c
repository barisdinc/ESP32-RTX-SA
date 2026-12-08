/*
 * Display demo for the N3B front panel's 320x240 ILI9341: the splash picture for 5 s, then a receiver screen on a simulated
 * band (radio_ui.c). The tuning encoder (GPIO 5 / 6, as in ESP32-RTX-SA) tunes in 10 Hz steps; left alone, the demo tunes
 * by itself.
 */
#include <stdio.h>
#include <string.h>

#include "assets.h"
#include "driver/gpio.h"
#include "driver/pulse_cnt.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd.h"
#include "radio_ui.h"

#define ENC_A 5
#define ENC_B 6

static const char *TAG = "demo";

static pcnt_unit_handle_t encoder(void)
{
    pcnt_unit_config_t uc = {.low_limit = -1000, .high_limit = 1000};
    pcnt_unit_handle_t unit;
    ESP_ERROR_CHECK(pcnt_new_unit(&uc, &unit));
    pcnt_glitch_filter_config_t fc = {.max_glitch_ns = 1000};
    ESP_ERROR_CHECK(pcnt_unit_set_glitch_filter(unit, &fc));
    pcnt_chan_config_t a = {.edge_gpio_num = ENC_A, .level_gpio_num = ENC_B};
    pcnt_chan_config_t b = {.edge_gpio_num = ENC_B, .level_gpio_num = ENC_A};
    pcnt_channel_handle_t ca, cb;
    ESP_ERROR_CHECK(pcnt_new_channel(unit, &a, &ca));
    ESP_ERROR_CHECK(pcnt_new_channel(unit, &b, &cb));
    pcnt_channel_set_edge_action(ca, PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE);
    pcnt_channel_set_level_action(ca, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    pcnt_channel_set_edge_action(cb, PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_DECREASE);
    pcnt_channel_set_level_action(cb, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE);
    ESP_ERROR_CHECK(pcnt_unit_enable(unit));
    ESP_ERROR_CHECK(pcnt_unit_clear_count(unit));
    ESP_ERROR_CHECK(pcnt_unit_start(unit));
    gpio_pullup_en(ENC_A);
    gpio_pullup_en(ENC_B);
    return unit;
}

void app_main(void)
{
    px_t *fb = heap_caps_malloc(LCD_W * LCD_H * sizeof(px_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!fb) {
        ESP_LOGE(TAG, "no memory for the frame buffer");
        return;
    }
    lcd_init();
    memcpy(fb, splash_565, sizeof(splash_565));
    lcd_rows(fb, 0, LCD_H);
    int64_t splash_end = esp_timer_get_time() + 5000000;

    ui_init(fb); /* while the picture shows */
    pcnt_unit_handle_t enc = encoder();
    while (esp_timer_get_time() < splash_end)
        vTaskDelay(pdMS_TO_TICKS(20));
    lcd_rows(fb, 0, LCD_H);

    int64_t last = esp_timer_get_time(), report = last;
    int frames = 0, last_count = 0;
    for (;;) {
        int count;
        pcnt_unit_get_count(enc, &count);
        int detents = (count - last_count) / 4; /* EC11: four edges a detent */
        if (detents) {
            last_count += detents * 4;
            ui_tune(-detents);
        }
        int64_t now = esp_timer_get_time();
        float dt = (now - last) * 1e-6f;
        last = now;
        rect_t r[UI_MAX_RECTS];
        int n = ui_frame(fb, dt, r);
        for (int i = 0; i < n; i++)
            lcd_rect(fb, r[i].x0, r[i].y0, r[i].x1, r[i].y1);
        frames++;
        if (now - report > 5000000) {
            ESP_LOGI(TAG, "%.1f frames/s", frames * 1e6 / (now - report));
            frames = 0;
            report = now;
        }
        vTaskDelay(1); /* lets the idle task run */
    }
}
