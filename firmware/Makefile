# ESP32-RTX-SA firmware: the stand-alone 13 cm transceiver, booted from the flash.
#
# Requires ESP-IDF v5.5 (for its headers, ROM linker scripts, a few clock sources and the vendor PHY library) and its
# xtensa-esp32s3-elf toolchain. After `. $IDF_PATH/export.sh`, `make` builds build/rtx-sa.bin and `make flash PORT=/dev/ttyACM0`
# writes the bootloader, the partition table and the image.
#
# Derived from the firmware Makefile of esp32-sdr-trx (https://github.com/jochenhammes/esp32-sdr-trx), images NB=1 TX=1 BEACON=1.

IDF_PATH ?= $(error IDF_PATH is not set; source ESP-IDF v5.5's export.sh)
CROSS ?= xtensa-esp32s3-elf-
ESPTOOL ?= esptool.py
PORT ?= /dev/ttyACM0
# The display (SCREEN): ili9341 (320x240 SPI TFT), ili9488 (480x320 SPI TFT) or oled (SSD1306 / SH1106); the last two are built in
# build-ili9488 and build-oled.
SCREEN ?= ili9341
BUILD ?= build$(if $(filter ili9341,$(SCREEN)),,-$(SCREEN))
PANEL_TFT := $(if $(filter oled,$(SCREEN)),0,$(if $(filter ili9488,$(SCREEN)),2,1))

CC := $(CROSS)gcc
NM := $(CROSS)nm
OBJDUMP := $(CROSS)objdump
IDF := $(IDF_PATH)/components
PROTOCOL := protocol

# Header directories, as ESP-IDF itself uses them for applications and for its bootloader (the latter compiles the SDK clock sources below).
APP_INCLUDE_DIRS := \
	soc/esp32s3/include soc/esp32s3/register soc/include esp_common/include \
	hal/esp32s3/include hal/include hal/platform_port/include \
	esp_rom/include esp_rom/esp32s3/include esp_rom/esp32s3 \
	esp_hw_support/include esp_hw_support/port/esp32s3/include \
	esp_phy/include esp_phy/esp32s3/include xtensa/include xtensa/esp32s3/include \
	esp_system/include esp_libc/include log/include esp_timer/include
SDK_INCLUDE_DIRS := \
	esp_hw_support/include esp_hw_support/include/soc esp_hw_support/include/soc/esp32s3 \
	esp_hw_support/dma/include esp_hw_support/ldo/include esp_hw_support/debug_probe/include \
	esp_hw_support/mspi_timing_tuning/include \
	esp_hw_support/mspi_timing_tuning/tuning_scheme_impl/include \
	esp_hw_support/power_supply/include esp_hw_support/port/include \
	esp_hw_support/include/esp_private esp_hw_support/port/esp32s3 \
	esp_hw_support/port/esp32s3/include esp_hw_support/mspi_timing_tuning/port/esp32s3 \
	esp_hw_support/mspi_timing_tuning/port/esp32s3/include \
	log/include esp_rom/include esp_rom/esp32s3/include esp_rom/esp32s3/include/esp32s3 \
	esp_rom/esp32s3 esp_common/include newlib/platform_include \
	xtensa/esp32s3/include xtensa/include xtensa/deprecated_include \
	soc/include soc/esp32s3 soc/esp32s3/include soc/esp32s3/register \
	efuse/include efuse/esp32s3/include spi_flash/include \
	hal/platform_port/include hal/esp32s3/include hal/include \
	bootloader_support/include bootloader_support/bootloader_flash/include \
	bootloader_support/private_include esp_security/include \
	esp_phy/include esp_phy/esp32s3/include
APP_INCLUDES := -I. -Isrc -I$(PROTOCOL) -I$(BUILD) $(addprefix -I$(IDF)/,$(APP_INCLUDE_DIRS))
SDK_INCLUDES := -I. $(addprefix -I$(IDF)/,$(SDK_INCLUDE_DIRS))

# radio.c, capture.c and dsp.c are shared with esp32-sdr-trx: these select its narrowband receiver, the transmitter and the
# stand-alone entry points.
RADIO_FLAGS := -DESPDR_NARROWBAND=1 -DESPDR_TX=1 -DESPDR_BEACON=1
# Extra defines, e.g. make BUILD=build-debug DEFS="-DRX_DEBUG=1 -DRADIO_GAIN=58" (rx.c, radio.h).
DEFS ?=

COMMON_FLAGS := -g -mlongcalls -ffunction-sections -fdata-sections
APP_CFLAGS := $(COMMON_FLAGS) -O3 -std=gnu11 -ffreestanding -fno-builtin -mtext-section-literals \
	-fno-tree-loop-distribute-patterns -Wall -Wextra -Werror $(RADIO_FLAGS) -DPANEL_TFT=$(PANEL_TFT) $(DEFS) \
	$(APP_INCLUDES)
# ESP-IDF sources, compiled as ESP-IDF compiles them for its bootloader.
SDK_CFLAGS := $(COMMON_FLAGS) -Os -std=gnu17 -freorder-blocks -fstrict-volatile-bitfields \
	-fno-builtin-memcpy -fno-builtin-memset -fno-builtin-bzero \
	-fno-jump-tables -fno-tree-switch-conversion -fno-stack-protector \
	-DBOOTLOADER_BUILD=1 -DESP_PLATFORM -DNON_OS_BUILD=1 -D_GNU_SOURCE \
	-DSOC_MMU_PAGE_SIZE=CONFIG_MMU_PAGE_SIZE -DSOC_XTAL_FREQ_MHZ=CONFIG_XTAL_FREQ \
	-Wno-unused-parameter $(SDK_INCLUDES)
ASFLAGS := -g -mlongcalls -mtext-section-literals -I$(PROTOCOL) -Isrc

APP_SOURCES := main.c panel.c $(if $(filter oled,$(SCREEN)),oled.c,tft.c) font.c settings.c platform.c radio.c capture.c dsp.c rx.c spectrum.c libc.c app_desc.c
SDK_SOURCES := \
	$(IDF)/esp_hw_support/port/esp32s3/rtc_clk.c \
	$(IDF)/esp_hw_support/port/esp32s3/rtc_init.c \
	$(IDF)/esp_hw_support/port/esp32s3/rtc_sleep.c \
	$(IDF)/esp_hw_support/port/esp32s3/rtc_time.c \
	$(IDF)/log/src/noos/log_timestamp.c \
	$(IDF)/esp_phy/esp32s3/phy_init_data.c

OBJECTS := \
	$(addprefix $(BUILD)/,$(APP_SOURCES:.c=.o)) \
	$(addprefix $(BUILD)/sdk/,$(notdir $(SDK_SOURCES:.c=.o))) \
	$(BUILD)/startup.o $(BUILD)/vectors.o $(BUILD)/dsp_core1.o

# The ROM loader refuses segments in the first 32 KB of instruction RAM (it keeps them for the flash cache): the exception vectors
# move into core 1's bank (which ends there; after them come its spectrum's buffers, memory.ld: spec), and two small flash-mapped
# segments carry the application descriptor that the bootloader checks.
MEMORY_LD := $(BUILD)/memory.ld
$(BUILD)/memory.ld: memory.ld Makefile | $(BUILD)
	sed -E -e 's/^(    vectors \(RX\)  : ORIGIN = )0x40374000, LENGTH = 0x4000/\10x4037B000, LENGTH = 0x800/' \
		-e 's/^(    core1   \(RX\)  : ORIGIN = 0x40378000, LENGTH = )0x4000/\10x3000/' \
		-e '/^MEMORY \{/a\    drom    (R)   : ORIGIN = 0x3C000020, LENGTH = 0x1000\n    irom    (RX)  : ORIGIN = 0x42000020, LENGTH = 0x1000' \
		-e '/^SECTIONS \{/a\    .flash.rodata : { KEEP(*(.rodata.app_desc)) } > drom\n    .flash.text : { KEEP(*(.flash.text)) } > irom' $< > $@

ROM_LD := $(IDF)/esp_rom/esp32s3/ld
LINKER_SCRIPTS := -T $(MEMORY_LD) -T $(ROM_LD)/esp32s3.rom.ld -T $(BUILD)/rom-libc.ld \
	-T $(ROM_LD)/esp32s3.rom.libgcc.ld -T $(ROM_LD)/esp32s3.rom.api.ld \
	-T $(IDF)/soc/esp32s3/ld/esp32s3.peripherals.ld
LIBRARIES := $(IDF)/esp_phy/lib/esp32s3/libphy.a -lgcc

# The ILI9341 screen's pictures: drawn on the PC by tools/ui/uigen.c (any C compiler, no libraries) into ui.bin, written to the
# flash after the logo by `make flash`, and ui_assets.h, which says where each one is (panel.c).
HOSTCC ?= cc
UI_ADDR := 0x150000
UI := $(if $(filter ili9341,$(SCREEN)),$(BUILD)/ui.bin)
UI_SOURCES := tools/ui/uigen.c tools/ui/gfx.c tools/ui/fonts.c

$(BUILD)/uigen: $(UI_SOURCES) tools/ui/gfx.h tools/ui/assets.h | $(BUILD)
	$(HOSTCC) -O2 -o $@ $(UI_SOURCES) -lm

$(BUILD)/ui.bin $(BUILD)/ui_assets.h &: $(BUILD)/uigen
	$(BUILD)/uigen $(BUILD)/ui.bin $(BUILD)/ui_assets.h

$(BUILD)/panel.o: $(if $(UI),$(BUILD)/ui_assets.h)

# The start-up logo (TFT only), written to the flash after the partitions by `make flash` (needs Python with Pillow).
SPLASH_ADDR := 0x110000
SPLASH_SIZE := $(if $(filter ili9488,$(SCREEN)),480 320,320 240)
SPLASH := $(if $(filter oled,$(SCREEN)),,$(BUILD)/splash.bin)
# The first of these with Pillow (ESP-IDF's environment puts its own Python, without it, first on the path).
PYTHON ?= $(firstword $(foreach p,python3 /usr/bin/python3,$(shell $(p) -c 'import PIL' 2>/dev/null && echo $(p))) python3)

.PHONY: all clean flash
.DEFAULT_GOAL := all
all: $(BUILD)/rtx-sa.bin

$(BUILD)/%.o: src/%.c $(wildcard src/*.h) $(wildcard $(PROTOCOL)/*.h) sdkconfig.h | $(BUILD)
	$(CC) $(APP_CFLAGS) -c $< -o $@

# The front panel and the display are not on the signal path: built for size, they leave room in core 0's bank.
$(BUILD)/panel.o $(BUILD)/oled.o $(BUILD)/tft.o $(BUILD)/font.o: APP_CFLAGS += -Os

$(BUILD)/sdk/%.o: | $(BUILD)/sdk
	$(CC) $(SDK_CFLAGS) -c $(filter %/$*.c,$(SDK_SOURCES)) -o $@

$(BUILD)/startup.o: src/startup.S | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/vectors.o: src/vectors.S | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

# Core 1's copy of the decimator, in core 1's own instruction bank.
$(BUILD)/dsp_core1.o: src/dsp.c src/dsp.h src/dsp_taps.h | $(BUILD)
	$(CC) $(APP_CFLAGS) -DDSP_TAPS_EXTERN -DDSP_FUNC=dsp_unit_core1 '-DDSP_ATTR=__attribute__((section(".core1_text")))' -c $< -o $@

# The ROM's memcpy/memset/memmove use ROM working memory; drop them so libc.c's versions are linked instead.
$(BUILD)/rom-libc.ld: $(ROM_LD)/esp32s3.rom.libc.ld | $(BUILD)
	sed -E '/^(memcpy|memset|memmove) = /d' $< > $@

$(BUILD)/rtx-sa.elf: $(OBJECTS) $(BUILD)/rom-libc.ld $(MEMORY_LD)
	$(CC) -nostdlib -Wl,--gc-sections -Wl,--orphan-handling=warn -Wl,--fatal-warnings \
		-Wl,-Map,$(BUILD)/rtx-sa.map $(LINKER_SCRIPTS) $(OBJECTS) \
		-Wl,--start-group $(LIBRARIES) -Wl,--end-group -o $@
	$(NM) -n $@ > $(BUILD)/rtx-sa.sym
	@# ROM linker scripts silently override same-named functions; every symbol this firmware defines must resolve inside the image.
	@for symbol in $$($(NM) -g --defined-only $(filter $(BUILD)/%.o,$(OBJECTS)) | awk 'NF == 3 {print $$3}'); do \
		address=$$(awk -v s="$$symbol" '$$3 == s {print $$1}' $(BUILD)/rtx-sa.sym); \
		case $$address in 400[0-5]*) echo "error: $$symbol resolves to ROM at 0x$$address" >&2; exit 1;; esac; \
	done
	$(OBJDUMP) -d $@ > $(BUILD)/rtx-sa.lst

$(BUILD)/rtx-sa.bin: $(BUILD)/rtx-sa.elf
	$(ESPTOOL) --chip esp32s3 elf2image $< -o $@

$(BUILD)/splash.bin: tools/splash.py tools/splash.jpeg | $(BUILD)
	$(PYTHON) tools/splash.py $(SPLASH_SIZE) $@

# Bootloader, partition table, image, logo and the ILI9341 screen's pictures. The settings live in the first sector of the `nvs` partition (0x9000).
flash: $(BUILD)/rtx-sa.bin $(SPLASH) $(UI)
	$(ESPTOOL) --chip esp32s3 --port $(PORT) write_flash --flash_mode dio --flash_freq 80m --flash_size detect \
		0x0 flash/bootloader.bin 0x8000 flash/partition-table.bin 0x10000 $(BUILD)/rtx-sa.bin \
		$(if $(SPLASH),$(SPLASH_ADDR) $(SPLASH)) $(if $(UI),$(UI_ADDR) $(UI))

$(BUILD) $(BUILD)/sdk:
	mkdir -p $@

clean:
	rm -rf $(BUILD)
