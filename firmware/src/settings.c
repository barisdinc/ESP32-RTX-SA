/*
 * Settings record in the flash. The image runs from RAM (code and data), so the cache can be suspended while the ROM's SPI flash
 * routines erase and write the sector; nothing else touches the flash meanwhile (no interrupts are used).
 */
#include "platform.h"
#include "settings.h"

#include "esp_rom_spiflash.h"
#if PANEL_TFT == 1
#include "tft.h"
#endif

#define SECTOR_ADDRESS 0x9000u /* the first sector of the `nvs` partition of the partition table in flash/ */
#define MAGIC 0x38585452u      /* "RTX8": RTX7 had no LO, RTX6 no volume, RTX5 no thermal switch, RTX4 no CW-P mode, RTX3 no equaliser, RTX2
                                  * an output level and a display type */
#define MAGIC_RTX7 0x37585452u /* the first OLD_SIZE bytes of struct settings; the LO from the defaults */
#define MAGIC_RTX6 0x36585452u /* as RTX7 with the volume at VOL_DEFAULT */
#define MAGIC_RTX5 0x35585452u /* as RTX6 with the thermal switch on */
#define OLD_SIZE 20u
_Static_assert(sizeof(struct settings) == 28, "RTX8 layout");

struct record {
    uint32_t magic;
    struct settings s;
    uint32_t check;
};

struct old_record { /* RTX5 .. RTX7 */
    uint32_t magic;
    uint8_t s[OLD_SIZE];
    uint32_t check;
};

struct settings settings;

uint32_t rom_Cache_Suspend_ICache(void);
void Cache_Resume_ICache(uint32_t autoload);
uint32_t rom_Cache_Suspend_DCache(void);
void Cache_Resume_DCache(uint32_t autoload);

static uint32_t checksum(const void *s, unsigned size)
{
    const uint8_t *p = s;
    uint32_t h = 2166136261u; /* FNV-1a */
    for (unsigned i = 0; i < size; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

static bool valid(const struct settings *s)
{
    return s->dial_hz >= DIAL_MIN_HZ && s->dial_hz <= DIAL_MAX_HZ && s->mode < MODE_COUNT && s->wpm >= WPM_MIN &&
           s->wpm <= WPM_MAX && s->qo100 <= 1 && s->thermal <= 1 && s->volume <= VOL_MAX && s->eq[0] >= 1 && s->eq[0] <= EQ_MAX && s->eq[1] >= 1 &&
           s->eq[1] <= EQ_MAX && s->eq[2] >= 1 && s->eq[2] <= EQ_MAX && s->rx_off_hz >= -OFFSET_MAX_HZ &&
           s->rx_off_hz <= OFFSET_MAX_HZ && s->tx_off_hz >= -OFFSET_MAX_HZ && s->tx_off_hz <= OFFSET_MAX_HZ &&
           s->lo_khz >= LO_MIN_KHZ && s->lo_khz <= LO_MAX_KHZ && s->lo_power < LO_POWERS && s->lo_ref < LO_REFS;
}

COLD(settings_load) void settings_load(const struct settings *defaults)
{
    union {
        struct record r;
        struct old_record o;
    } u;
    settings = *defaults;
    uint32_t i = rom_Cache_Suspend_ICache(), d = rom_Cache_Suspend_DCache();
    esp_rom_spiflash_result_t ok = esp_rom_spiflash_read(SECTOR_ADDRESS, (uint32_t *)&u, sizeof(u));
    Cache_Resume_DCache(d);
    Cache_Resume_ICache(i);
    if (ok != ESP_ROM_SPIFLASH_RESULT_OK)
        return;
    struct settings s = *defaults;
    if (u.r.magic == MAGIC) {
        if (u.r.check != checksum(&u.r.s, sizeof(u.r.s)))
            return;
        s = u.r.s;
    } else if (u.o.magic == MAGIC_RTX5 || u.o.magic == MAGIC_RTX6 || u.o.magic == MAGIC_RTX7) {
        if (u.o.check != checksum(u.o.s, OLD_SIZE))
            return;
        __builtin_memcpy(&s, u.o.s, OLD_SIZE); /* the same fields in the same places; the switch and the volume in what was padding */
        if (u.o.magic == MAGIC_RTX5)
            s.thermal = 1;
        if (u.o.magic != MAGIC_RTX7)
            s.volume = VOL_DEFAULT;
    } else {
        return;
    }
    if (valid(&s))
        settings = s;
}

bool settings_save(void)
{
    struct record r = {.magic = MAGIC, .s = settings};
    r.check = checksum(&r.s, sizeof(r.s));
#if PANEL_TFT == 1
    tft_flash_release(); /* the screen reads the flash through SPI1 too */
#endif
    uint32_t i = rom_Cache_Suspend_ICache(), d = rom_Cache_Suspend_DCache();
    bool ok = esp_rom_spiflash_erase_sector(SECTOR_ADDRESS / 4096) == ESP_ROM_SPIFLASH_RESULT_OK &&
              esp_rom_spiflash_write(SECTOR_ADDRESS, (const uint32_t *)&r, sizeof(r)) == ESP_ROM_SPIFLASH_RESULT_OK;
    Cache_Resume_DCache(d);
    Cache_Resume_ICache(i);
    return ok;
}
