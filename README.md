# ESP32-RTX-SA: Stand-Alone 13 cm All-Mode Transceiver

**English** | [Türkçe](README.tr.md)

An ESP32-S3 dev board, a display (a 2.8" 320×240 TFT or a small OLED), a rotary encoder, a few buttons and a microphone make a transceiver for the 13 cm band
(2320–2450 MHz). It works without a PC: it boots from the flash and starts receiving. Hold PTT to transmit
**USB, LSB, AM or FM** voice, or to key **CW**; in **CW-P** an iambic paddle keys it. The front panel sets the frequency, mode and CW speed, and the settings
survive a reset. With PTT released, the same image receives the selected mode and plays the audio as PWM on GPIO 18
(checked on the air in USB, see Measured).

> **This project is built on the research of Jochen Hammes ([@jochenhammes](https://github.com/jochenhammes)).**
> He found and measured how to turn the ESP32-S3's own Wi-Fi radio into a transmitter in
> **[esp32-sdr-trx](https://github.com/jochenhammes/esp32-sdr-trx)**. The method steers the chip's PHY test tone in frequency and
> level 40 000 times a second (polar modulation). He also measured the gain curve, wrote the SSB modulator and the thermal drift
> model, and published all of it under the 0BSD licence. esp32-sdr-trx itself builds on
> **[eSpDR](https://github.com/h0m3us3r/eSpDR) by h0m3us3r**, who worked out the radio bring-up and the LO tuning.
> ESP32-RTX-SA packages that work as a stand-alone radio. Its own additions are:
> - the front panel, display and settings storage
> - PTT and the CW paddle keyer
> - the LSB, AM and FM modes, the CW key and the TX equaliser.
>
> See [NOTICE](NOTICE) for which file comes from where.

## Part of the yATOLYE QO-100 work

ESP32-RTX-SA adds to the long-running QO-100 (Es'hail-2) work of the **yATOLYE** group. It is a new one in a series of projects
that make the satellite easy to reach:

- [QO-100_UpConverter](https://github.com/barisdinc/QO-100_UpConverter): an up-converter for HF / VHF transceivers
- [N3B](https://github.com/barisdinc/N3B_SDR_Transceiver_HW) ([firmware](https://github.com/barisdinc/N3B_SDR_Transceiver_FW)): an open-source SDR transceiver for QO-100
- [ESP32-DATV-SA](https://github.com/barisdinc/ESP32-DATV-SA): a stand-alone DVB-S2 (DATV) transmitter on an ESP32-C3

It uses the same approach: a cheap, common board that works on its own, without a PC. The default frequency, 2400.277 MHz, lies in
the uplink of the QO-100 narrowband transponder (2400.050–2400.300 MHz). To reach the satellite, the microwatts of the board still
need an amplifier and a dish (see the notes below).

> [!IMPORTANT]
> **Transmitting needs an amateur radio licence** that covers the frequency, the mode and your call sign.
>
> **The receiver is a Wi-Fi front end.** It hears strong nearby signals well, but expect Wi-Fi-class sensitivity, far below that
> of a PlutoSDR (esp32-sdr-trx's receiver guide).
>
> **The output is weak:** some microwatts from the module's PCB antenna, according to esp32-sdr-trx's measurements. Treat it as a
> beacon or a test source for short distances, or follow it with a filtered amplifier.

<p align="center">
  <img src="docs/images/esp32-s3-devkitc.svg" alt="ESP32-S3-DevKitC-1 with the used pins" height="420">
  &nbsp;&nbsp;
  <img src="docs/images/oled-module.svg" alt="SH1106 / SSD1306 OLED module showing the ESP32-RTX-SA screen" height="260">
</p>
<p align="center"><img src="docs/images/modules.svg" alt="EC11 encoder, MAX9814 microphone module, K1 K2 K3 and PTT buttons"></p>
<p align="center"><sub>Drawings, not photos: ESP32-S3-DevKitC-1, 1.3" SH1106 / 0.96" SSD1306 OLED module, EC11 encoder,
MAX9814 microphone module, buttons.</sub></p>

## Features

| | |
|---|---|
| Band | 2320.000–2450.000 MHz, 10 Hz steps: the 13 cm band (2300–2450 MHz) from where the transmitter reaches |
| Modes | CW (PTT as a straight key), CW-P (iambic paddle), USB, LSB, AM, FM (narrow, ±2.5 kHz) |
| Power | always the full level of the chip; an attenuator or the amplifier sets the power (see Known limitations) |
| CW | 5–40 WPM, 5 ms rise and fall; CW-P: iambic A keyer with an element memory on GPIO 10 (dot) and 11 (dash) |
| TX equaliser | LOW (shelf at 500 Hz), MID (peak at 1.2 kHz), HIGH (shelf at 2 kHz), levels 1–10: 5 is flat, 3 dB a step (−12 to +15 dB) |
| Display | **ILI9341 2.8" 320×240 SPI TFT** (the default; ILI9488 4" 480×320 with `make SCREEN=ili9488`), or a 128×64 OLED, **SH1106 (1.3") or SSD1306 (0.96")** (`make SCREEN=oled`, `OLED_SH1106`; found at I2C address 0x3C or 0x3D); see [ILI9341 display](#ili9341-display) |
| Controls | EC11 encoder with push button, K1 K2 K3, PTT, a CW paddle (optional); operated like [ESP32-DATV-SA](https://github.com/barisdinc/ESP32-DATV-SA) |
| Settings | frequency, mode, WPM, equaliser, crystal drift correction (X), QO-100 mode, its offsets and the volume are kept in the flash |
| Offsets | RX and TX of ±999.99 kHz from the dial, in every mode |
| QO-100 | the screen shows the downlink (dial + 8089.5 MHz); PTT transmits in the selected mode as usual |
| Frequency stability | the thermal drift correction of esp32-sdr-trx (on-chip temperature sensor and a crystal model), switched off on the panel (X) for a GPSDO reference; a crystal offset is set at build time |
| Receiver | USB, LSB, CW, AM, FM (only USB checked on the air); 250 ksps IQ, LO 50 kHz below the dial, AGC, PWM audio on GPIO 18 |
| RX/TX | GPIO 12 high while transmitting, for an external LNA and PA; the RGB LED green in RX, red in TX |
| Host | none. The image boots from the flash; USB is needed only to write the image |

## Block diagram

![Block diagram](docs/images/block-diagram.svg)

The firmware runs bare-metal on core 0 as one loop that runs every 25 µs (40 kHz). Each pass:
- reads the encoder and buttons and advances the display by a few I2C bits;
- every fifth pass (8 kHz) takes a microphone sample through the band-pass filter (300–2700 Hz) and the AGC;
- computes the next carrier update: a gain code, plus a frequency offset that goes into the low byte of the RF PLL's
  sigma-delta word.

In SSB this polar modulation uses the analytic signal of a 31-tap Hilbert transformer. AM changes only the level, FM only the
frequency, and CW switches the carrier with ramps. Each pass takes at most 21 µs of its 25 µs budget, display included, as measured
with an instrumented build.

## Parts

| Part | Notes |
|---|---|
| ESP32-S3 dev board | ESP32-S3-DevKitC-1 or a compatible board with a WROOM-1 module (PCB antenna) or WROOM-1U (u.FL) |
| TFT 320×240, SPI | 2.8" **ILI9341** module (VCC GND CS RESET DC SDI SCK LED SDO), as in the N3B front panel; the touch controller, if there is one, is not used |
| or OLED 128×64, I2C | 1.3" **SH1106** or 0.96" **SSD1306**, 4 pins (GND VCC SCL SDA); the modules have their own pull-ups (`make SCREEN=oled`) |
| Rotary encoder | EC11 or a KY-040 module (CLK DT SW); 4 transitions per detent (`ENC_TRANSITIONS` in `panel.c` for others) |
| 4 push buttons | K1, K2, K3, PTT, each to GND |
| CW paddle (optional) | dot and dash contacts to GND, for CW-P |
| Microphone module | **MAX9814** (with AGC) or MAX4466 at 3.3 V; a bare electret is far too weak for the ADC |

## Wiring

![Wiring](docs/images/wiring.svg)

| ESP32-S3 GPIO | Connects to | |
|---|---|---|
| 3V3 / GND | VCC / GND of the display, encoder and microphone; the TFT's LED (backlight) to 3V3 | the other side of every button goes to GND |
| **8** | TFT **SDI** (MOSI) / OLED **SDA** | TFT: SPI at 6.7 MHz; OLED: bit-banged I2C |
| **9** | TFT **SCK** / OLED **SCL** | |
| **13** | TFT **DC** (RS) | data / command |
| **14** | TFT **RESET** | |
| **21** | TFT **CS** | low during each transfer |
| **5** | encoder **DT** (B) | swap 5 and 6 if it turns the wrong way |
| **6** | encoder **CLK** (A) | |
| **7** | encoder **SW** (push) | = K3 |
| **15** | **K2** | previous field / cursor left; hold: cancel |
| **16** | **K3** | edit / confirm (saves) |
| **17** | **K1** | next field / cursor right |
| **4** | **PTT** | transmit while held |
| **10** | paddle **dot** | CW-P |
| **11** | paddle **dash** | CW-P |
| **12** | **RX/TX** out | high while transmitting, low while receiving: switches an external LNA and PA (or a sequencer) |
| 48 and 38 | RGB LED | the board's own WS2812: green while receiving, red while transmitting (v1.0 boards and most copies use 48, v1.1 uses 38; both are driven) |
| **1** | microphone **OUT** | ADC1 channel 0, 0 to 3.1 V |
| **39** | ADF4351 **CLK** | the synthesiser, written at start-up (bit-banged) |
| **40** | ADF4351 **DATA** | |
| **41** | ADF4351 **LE** | |
| **42** | ADF4351 **CE** | high: chip on (or tie CE to 3V3 on the board) |
| **2** | ADF4351 **MUX** | its digital lock detect: low for 10 ms, and the synthesiser is written again (then not before 1 s) |
| **18** | audio **out** | PWM, 156 kHz carrier: two RC low-pass stages (1 kΩ + 100 nF, then 10 kΩ + 10 nF) and a small amplifier to a speaker or headphones; with a single stage a class D amplifier (PAM8403) whistles, its switching beating with the carrier |

**ADF4351.** An ADF4351 EVAL board with its own 25 MHz reference makes 1660.5 MHz on RFOUT A at −4 dBm by default (the VCO at
3321 MHz divided by 2; INT 132, FRAC 21, MOD 25, the output muted until it locks). It is powered from its own input; the
grounds are joined. The LO field opens the LO setup (ILI9341): frequency, output power (−4, −1, +2, +5 dBm) and reference
(10 to 100 MHz), saved with the settings; `adf_plan()` in `firmware/src/main.c` makes the registers from them. While receiving, a lost lock stops the
run for the 0.4 ms the writing takes; the receiver then starts again. The board's lock LED shows the same lock detect.

All inputs use the internal pull-ups and are active low. GPIO 12 floats for a few milliseconds after a reset: give the
LNA / PA switch a 10 kΩ pull-down so that it starts in RX. GPIO 0, 3, 45 and 46 (strapping pins), 19 and 20 (USB) and 26–37
(flash, PSRAM) are not used. Pins are `#define`s in `firmware/src/panel.h` and `main.c`.

## ILI9341 display

![ILI9341 screens](docs/images/ili9341-screens.png)

<sub>Rendered on a PC from the firmware's own drawing code: receiving with the frequency selected; the 1 kHz digit being
edited; QO-100 mode with offsets; the equaliser with MID being raised.</sub>

A 2.8" 320×240 module with an ILI9341 controller on SPI, the one in the N3B V/U/SHF & QO100 transceiver's front panel. The
fields and buttons work as on the OLED (see Operation), only larger and in colour:

| Row | Shows |
|---|---|
| top | the mode (USB, CW, ...), three times the font size; at the right **RX** on green or **TX** on red |
| frequency | the whole frequency (`2400.277.00`, or the downlink `10489.777.00` in QO-100 mode), digits 24×56 pixels |
| fields | **QO OFF / QO-100**, **WPM**, **SPAN**, **LVL**, **VOL**, **X ON / X OFF**, **EQ**, twice the font size |
| bottom | the **RX** and **TX** offsets in kHz |

A selected field is yellow and underlined. While it is edited it is black on yellow; for the frequency and the offsets only
the digit under the cursor is. The equaliser screen shows **LOW**, **MID** and **HIGH**, each with a bar of ten segments and
its level.

**Waterfall and spectrum.** The right of the screen shows the received band around the dial, the frequency running down
(the lowest at the top, the dial in the middle on a line): a waterfall whose newest line enters at the right and moves left,
and beside it the spectrum of that line, bars from the waterfall's side with a pale yellow trace along their ends. **SPAN**
chooses the width: 5, 10, 25 or 50 kHz (the default); **LVL** (1–9, 5 by default) moves the colour scale 3 dB a step, a higher
level showing weaker signals. The scale spans 36 dB above a noise floor it follows. Both take effect at once and are not
saved. The work is on core 1, between the capture's polls (`firmware/src/spectrum.c`): the 250 ksps IQ is shifted so the
dial is at 0 Hz, halved 2 to 5 times by half-band filters, and taken through a 256-point FFT with a Hann window; the power is
averaged over the blocks made while the screen draws the line before (30 a second at 5 kHz, 170 at 50 kHz). About 8 lines a
second reach the screen. Core 0 only draws: the controller's vertical scroll moves the waterfall, so a new line is one column
of pixels. After a retune the first line only finds the noise floor and is not shown.

**Wiring** (module → ESP32-S3): SDI (MOSI) → GPIO 8, SCK → 9, DC/RS → 13, RESET → 14, CS → 21, LED → 3V3, VCC → 3V3 (or 5 V
if the module has its own regulator), GND → GND. SDO (MISO) and the touch pins (T_*) stay open. These are the OLED's two pins
plus three: the encoder, buttons, PTT, paddle and microphone stay where they are. On the N3B front panel's 20-pin header J1:
pin 1 DC, 2 CS, 3 MOSI, 4 SCK, 5 RESET, 6 +5 V (display and backlight), 18–20 GND; 11–13 K2, K3, K1 (GPIO 15, 16, 17), 14–16
encoder B, A, push (GPIO 5, 6, 7), 17 PTT (GPIO 4). Pin 8 carries +12 V: leave it, and 7, 9 and 10, unconnected.

**How it is drawn.** Over SPI the controller takes 18-bit colour, three bytes a pixel; a frame buffer does not fit in the
ESP32-S3's RAM. The screen is drawn as about twenty text boxes instead (`firmware/src/tft.c`), and only a box that changed is
sent again, its pixels made from the font as they go out. The main loop hands the SPI peripheral 21 pixels (63 bytes) when
the previous ones are out, and the transfer runs while the loop goes on. The SPI clock is 6.7 MHz (80 MHz / 12): the module
on the N3B panel, through its header and wires, worked up to 8 MHz and lost commands at 10 MHz (the ILI9341's rated write
clock). A digit takes about 6 ms, the whole screen 0.3 s. The 25 µs loop keeps its budget: measured on the bench with a 40 MHz
clock, transmitting and redrawing the screen all the time, a pass took 13.3 µs; at 6.7 MHz most calls find the bus still busy
and return at once. CS goes high between transfers, so a glitch on the clock line cannot shift
the bytes for good.

**If the picture is wrong** (in `firmware/src/tft.c`):
- upside down: `MADCTL` 0xE8 → 0x28;
- red and blue swapped: `MADCTL` 0xE8 → 0xE0 (an RGB module);
- tones the wrong way round (black as white, dark tones light): `INVERT` 0 → 1 (a module that needs the inversion);
- noise, missing parts or nothing: a larger `SPI_DIV`, shorter wires, a second ground wire.

`make SCREEN=ili9488` builds for a 4" 480×320 ILI9488 module instead (the same pins, larger digits, 42×84 pixels); that build
has not been run on a module yet.

## Operation

![Screens](docs/images/screens.svg)

At power-up the radio receives (**RX**) until PTT is pressed, or in CW-P a paddle.

| | Browse (a field is underlined) | Edit (the field is inverted) |
|---|---|---|
| Encoder | select the next / previous field | change the value |
| K1 | next field | frequency: cursor one digit right (smaller step) |
| K2 | previous field | frequency: cursor one digit left; other fields: cancel |
| K2 held 0.8 s | – | cancel, back to the old value |
| K3 or encoder push | edit the field; on **EQ**: open the equaliser | confirm; the settings are written to the flash |

- **Frequency.** The kHz and 10 Hz digits are shown large, the MHz digits small at the left under the mode. Its cursor moves over the 10 MHz, 1 MHz, 100 kHz, 10 kHz, 1 kHz, 100 Hz and 10 Hz digits. The radio follows the
  encoder while you turn it, and a cancel returns to the old frequency.
- **Mode.** CW → CW-P → USB → LSB → AM → FM. In CW, PTT keys a plain carrier (a straight key).
- **CW-P.** The paddle keys an iambic keyer (mode A, with an element memory) at the WPM speed: a dot is 1.2 s / WPM, a dash
  three dots, with a one-dot gap. Both paddles squeezed alternate dots and dashes. After a word gap (seven dots) without a
  paddle the radio receives again. PTT still keys a plain carrier.
- **WPM.** 5–40.
- **X ON / X OFF.** The thermal drift correction of the crystal, on by default. Turn it off when the board's 40 MHz comes from a
  GPSDO instead of its crystal: the reference does not drift with the chip's temperature then.
- **EQ.** K3 opens the equaliser screen: **LOW**, **MID** and **HIGH**, each 1–10 with a bar. They shape the microphone's sound
  before the AGC, so the overall level stays the same. K3 on **EQ** at the top, or K2 held, returns to the main screen.
- **QO OFF / QO-100.** QO-100 mode, see below.
- **RX, TX.** The receive and transmit offsets in kHz, in every mode: the radio receives at the dial plus RX and transmits
  at the dial plus TX. K1 and K2 move the cursor over the 100 kHz to 10 Hz digits.
- **VOL.** The receive volume, 0 (off) to 20 in 2 dB steps; 17 is the level the radio had before there was a control. It
  changes while you turn the encoder, and a cancel returns to the old level.

### QO-100 mode

To hear your own signal come back from the satellite, the downlink (10489.5–10490 MHz) has to reach the board at 2.4 GHz, for
example from an LNB whose local oscillator is changed to 8089.5 MHz. With **QO-100** selected:

- The frequency on the screen is the downlink: the dial plus 8089.5 MHz (`10489.777.00` for a dial of 2400.277 MHz).
- The **RX** offset takes up the error of the LNB's oscillator, the **TX** offset that of the board's crystal (the offsets apply
  in every mode).
- PTT transmits in the selected mode as in any other mode; released, the board receives.

## Build and flash

Requires [ESP-IDF v5.5](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/get-started/). The build uses its
toolchain, headers, ROM linker scripts and PHY library, but not its build system.

```sh
. ~/esp/esp-idf/export.sh
cd firmware
make                                  # build/rtx-sa.bin (ILI9341)
make SCREEN=ili9488                   # build-ili9488/rtx-sa.bin
make SCREEN=oled                      # build-oled/rtx-sa.bin (SSD1306 / SH1106)
make flash PORT=/dev/ttyACM0          # bootloader 0x0, partition table 0x8000, image 0x10000, TFT start-up logo 0x110000
                                      # (tools/splash.py, needs Python with Pillow; overwrites the flash)
```

Later updates only need the image: `esptool.py --chip esp32s3 --port /dev/ttyACM0 write_flash 0x10000 build/rtx-sa.bin`. The
settings live in sector `0x9000` (`nvs` partition). `esptool.py erase_region 0x9000 0x1000` returns to the defaults.

Build-time settings at the top of `firmware/src/main.c`:
- the defaults for frequency, mode and WPM
- `OLED_SH1106`, the OLED type (with `SCREEN=oled`): 1 SH1106, 0 SSD1306 (either shows, only 2 pixels apart)
- `XTAL_PPB`, the crystal correction, e.g. `+23000` if the carrier is 55 kHz low at 2400 MHz
- the AM depth, the FM deviation, the SSB pilot carrier (`SSB_CARRIER`, off) and the SSB pause gate (`SSB_GATE`)
- the thermal model (`TH_*`; switched on and off on the panel with X).

To check the receiver without the display or an audio amplifier, build a debug image. While receiving, it sends the IQ around
the station, the demodulated audio and the input level over the board's native USB port. `tools/rx_debug.py` reads them:

```sh
make BUILD=build-debug DEFS="-DRX_DEBUG=1"   # optional: -DRADIO_GAIN=N, receive gain selector (default 24)
esptool.py --chip esp32s3 --port /dev/ttyACM0 write_flash 0x10000 build-debug/rtx-sa.bin
python3 tools/rx_debug.py /dev/ttyACM1 4 spectrum.png audio.wav   # the native USB port, not the UART
```

## Measured

On one ESP32-S3-DevKitC-1 compatible board, received with a PlutoSDR. A 1 kHz test tone replaced the microphone for the voice modes.

| | Result |
|---|---|
| CW-P | 15 WPM, paddle simulated in the firmware: dots 80 ms, dashes 240 ms, gaps 80 ms; squeezed: dot and dash alternate; back to receiving after the word gap |
| USB | tone 1.0 kHz above the carrier; other sideband below −34 dB |
| LSB | tone 1.0 kHz below the carrier; other sideband −32 dB |
| TX equaliser | USB, five equal tones (500–2500 Hz) instead of the microphone, levels relative to the strongest: flat 0 / −1.5 / −2.5 / −4.0 / −5.9 dB; LOW 10, HIGH 1: 0 / −7.2 / −10.7 / −16.0 / −22.4 dB; MID 10, LOW and HIGH 1: −14.6 / 0 / −3.1 / −14.3 / −22.6 dB |
| SSB carrier | USB, two tones (700 and 1900 Hz) for 2 s, then 2 s of silence: carrier −45 dBc (PEP) with the tones, −38 dBc in the pauses, at the dial frequency; with espdr-tx's 5 % pilot and no gate it was −19 and −10 dBc. Third-order IMD about −30 dBc |
| AM | sidebands −8 / −11.5 dBc at ±1 kHz (about 65 % modulation; the asymmetry is the gain control's phase shift) |
| FM | Bessel lines at ±1, 2, 3, 4 kHz with the carrier nulled: modulation index 2.4, i.e. 2.4 kHz deviation |
| Timing | worst loop pass 16.3 µs of 25 µs in USB with the display redrawing all the time (the screen is drawn in 41 parts, at most 6.4 µs each) |
| Receiving with the ILI9341 screen | debug image, `tools/rx_debug.py`: core 0 has about 1 % to spare while receiving (extra work of 4 µs every 16 ticks was tolerated; 1 µs every tick, or 2 µs every 4, made the capture miss its banks and restart, heard as dropouts). The S meter's needle had caused that; with a screen step every 8 ticks and no step longer than about 7 µs, no restart in 2 minutes of the screen redrawn all the time |
| Waterfall and spectrum | debug image, `tools/rx_debug.py`, QO-100 beacon at 10489.750: the beacon above the dial where USB hears it; 5 kHz span 29.6 blocks and 8.6 lines a second, 50 kHz 173 blocks and 7.7 lines; no capture restart in 25 s at each span, the audio continuous; the longest step on core 1 9 µs |
| Settings | written to and read back from the flash; frequency and WPM restored after a reset |
| Receiver | USB, a PlutoSDR tone at 0 dB gain, read with `tools/rx_debug.py`: 47–52 dB above the noise in the 31.25 ksps IQ, a 1.1 kHz audio tone 80 dB above its spectrum's median; no lost samples; the tone appeared 4.5 kHz above the PlutoSDR's setting |

### Known limitations

- **Receiver.** Only USB has been checked on the air. The chip has a strong spur at exactly 2400.000 and 2440.000 MHz
  (esp32-sdr-trx's receiver guide): a test tone there was not heard; the same tone a few hundred kHz higher was.
- **Crystal error.** The board's frequency is only as good as its 40 MHz crystal. This one was 55 kHz low at 2400 MHz (PlutoSDR
  reference error included); set `XTAL_PPB` to correct it.
- **Thermal drift.** The model numbers are those of esp32-sdr-trx's board 1, not of every board. On another board, the first 16 s
  of CW drifted −160 Hz with the correction and +60 Hz without it. Fit your own with esp32-sdr-trx's `scripts/drift/`.
- **Phase jumps.** About every 105 ms the carrier jumps by roughly 100° in phase for 0.5 ms. The image of esp32-sdr-trx shows
  the same jumps, so they come from the chip, not from this code.
- **Spurious lines.** Some lines 4–6 kHz below the carrier sit about 30 dB down, also in plain CW.
- **No power setting.** On this board the gain codes span only 13–15 dB, and the AGC holds the speech peaks about 6 dB under
  the strongest code. Quiet parts of the envelope cannot go lower, so the transmitter switches the tone off in pauses
  (`SSB_GATE`). A lower level would push the speech peaks down to the weakest code, where USB and LSB lose their envelope and
  keep only the phase, so the transmitter always runs at full level. Set the power with an attenuator or the amplifier.
- **The PLL's quantisation noise.** It leaves a pedestal around the carrier; esp32-sdr-trx's transmitter guide gives the
  numbers.

## Repository

```
firmware/
  src/main.c        PTT: receive or transmit; modes, microphone, CW, thermal correction
  src/rx.c          receiver: NCO, filters, demodulators, AGC, PWM audio
  src/capture.c ... IQ capture and decimator (from esp32-sdr-trx)
  src/panel.c       front panel: fields, encoder, buttons, screen
  src/tft.c         ILI9341 / ILI9488 driver: SPI, text boxes sent a few pixels a tick, the waterfall's scroll
  src/spectrum.c    waterfall and spectrum lines, made on core 1
  src/oled.c        SSD1306 / SH1106 driver, non-blocking bit-banged I2C
  src/font.c        the 5x7 font of both displays
  src/settings.c    settings record in the flash (ROM SPI flash routines)
  src/radio.c ...   radio bring-up, receiver and transmitter entry points (from esp32-sdr-trx)
  flash/            ESP-IDF bootloader and partition table
  tools/rx_debug.py reads the receiver's debug stream (RX_DEBUG=1)
docs/images/        drawings (generated SVG)
```

## Credits and licence

- **Jochen Hammes ([@jochenhammes](https://github.com/jochenhammes)).**
  [esp32-sdr-trx](https://github.com/jochenhammes/esp32-sdr-trx) is the original research and code of the transmitter this
  project uses.
- **h0m3us3r.** [eSpDR](https://github.com/h0m3us3r/eSpDR), the ESP32-S3 radio bring-up that esp32-sdr-trx builds on.
- **[ESP32-DATV-SA](https://github.com/barisdinc/ESP32-DATV-SA).** The model for the front panel's controls.
- Ported, extended and documented with Claude Code (Anthropic) as the coding assistant. Every measurement above was taken on
  hardware.

Licence: [Zero-Clause BSD](LICENSE), as esp32-sdr-trx and eSpDR. The bootloader and partition table in `firmware/flash/` are
Espressif's (Apache-2.0). See [NOTICE](NOTICE).
