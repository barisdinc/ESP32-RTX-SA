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
#define MAGIC 0x37585452u      /* "RTX7": RTX6 had no volume, RTX5 no thermal switch, RTX4 no CW-P mode, RTX3 no equaliser, RTX2 an output level
                                  * and a display type */
#define MAGIC_RTX6 0x36585452u /* read as RTX7 with the volume at VOL_DEFAULT */
#define MAGIC_RTX5 0x35585452u /* read as RTX7 with the thermal switch on and the volume at VOL_DEFAULT */
_Static_assert(sizeof(struct settings) == 20, "RTX5, RTX6 and RTX7 share the record layout");

struct record {
    uint32_t magic;
    struct settings s;
    uint32_t check;
};

struct settings settings;

uint32_t rom_Cache_Suspend_ICache(void);
void Cache_Resume_ICache(uint32_t autoload);
uint32_t rom_Cache_Suspend_DCache(void);
void Cache_Resume_DCache(uint32_t autoload);

static uint32_t checksum(const struct record *r)
{
    const uint8_t *p = (const uint8_t *)&r->s;
    uint32_t h = 2166136261u; /* FNV-1a */
    for (unsigned i = 0; i < sizeof(r->s); i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

static bool valid(const struct settings *s)
{
    return s->dial_hz >= DIAL_MIN_HZ && s->dial_hz <= DIAL_MAX_HZ && s->mode < MODE_COUNT && s->wpm >= WPM_MIN &&
           s->wpm <= WPM_MAX && s->qo100 <= 1 && s->thermal <= 1 && s->volume <= VOL_MAX && s->eq[0] >= 1 && s->eq[0] <= EQ_MAX && s->eq[1] >= 1 &&
           s->eq[1] <= EQ_MAX && s->eq[2] >= 1 && s->eq[2] <= EQ_MAX && s->rx_off_hz >= -OFFSET_MAX_HZ &&
           s->rx_off_hz <= OFFSET_MAX_HZ && s->tx_off_hz >= -OFFSET_MAX_HZ && s->tx_off_hz <= OFFSET_MAX_HZ;
}

COLD(settings_load) void settings_load(const struct settings *defaults)
{
    struct record r;
    settings = *defaults;
    uint32_t i = rom_Cache_Suspend_ICache(), d = rom_Cache_Suspend_DCache();
    esp_rom_spiflash_result_t ok = esp_rom_spiflash_read(SECTOR_ADDRESS, (uint32_t *)&r, sizeof(r));
    Cache_Resume_DCache(d);
    Cache_Resume_ICache(i);
    if (ok != ESP_ROM_SPIFLASH_RESULT_OK || r.check != checksum(&r))
        return;
    if (r.magic == MAGIC_RTX5 || r.magic == MAGIC_RTX6) { /* the same layout: the switch and the volume in what was padding */
        if (r.magic == MAGIC_RTX5)
            r.s.thermal = 1;
        r.s.volume = VOL_DEFAULT;
    } else if (r.magic != MAGIC) {
        return;
    }
    if (valid(&r.s))
        settings = r.s;
}

bool settings_save(void)
{
    struct record r = {.magic = MAGIC, .s = settings};
    r.check = checksum(&r);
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
