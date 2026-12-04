# ESP32-RTX-SA: Stand-Alone 13 cm All-Mode Transceiver

**English** | [Türkçe](README.tr.md)

[Initial Youtube test video](https://youtu.be/ONShkakawB8)

An ESP32-S3 dev board, a small OLED, a rotary encoder, a few buttons and a microphone make a transceiver for the 13 cm band
(2320–2450 MHz). It works without a PC: it boots from the flash and starts receiving. Hold PTT to transmit
**USB, LSB, AM or FM** voice, or to key **CW**; **SEND CQ** on the panel sends a CW call. The front panel sets the frequency, mode and CW speed, and the settings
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
> - the CQ call and PTT
> - the LSB, AM and FM modes and the CW key.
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
> **Transmitting needs an amateur radio licence** that covers the frequency, the mode and your call sign. Change `CW_MESSAGE` in
> `firmware/src/main.c` to your own call before you transmit. `TANET-777` is only the example in this repository.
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
| Modes | CW (CQ call from the panel, and PTT as a straight key), USB, LSB, AM, FM (narrow, ±2.5 kHz) |
| Power | always the full level of the chip; an attenuator or the amplifier sets the power (see Known limitations) |
| CW | 5–40 WPM, 5 ms rise and fall; the message is set at build time |
| Display | 128×64 OLED, **SH1106 (1.3") or SSD1306 (0.96")**, chosen at build time (`OLED_SH1106`); found at I2C address 0x3C or 0x3D |
| Controls | EC11 encoder with push button, K1 K2 K3, PTT; operated like [ESP32-DATV-SA](https://github.com/barisdinc/ESP32-DATV-SA) |
| Settings | frequency, mode, WPM, QO-100 mode and its offsets are kept in the flash |
| QO-100 tuning | the screen shows the downlink (dial + 8089.5 MHz); RX and TX offsets of ±999.99 kHz; PTT sends 200 ms of carrier, then listens for 800 ms, and again |
| Frequency stability | the thermal drift correction of esp32-sdr-trx (on-chip temperature sensor and a crystal model); a crystal offset is set at build time |
| Receiver | USB, LSB, CW, AM, FM (only USB checked on the air); 250 ksps IQ, LO 50 kHz below the dial, AGC, PWM audio on GPIO 18 |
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
| OLED 128×64, I2C | 1.3" **SH1106** or 0.96" **SSD1306**, 4 pins (GND VCC SCL SDA); the modules have their own pull-ups |
| Rotary encoder | EC11 or a KY-040 module (CLK DT SW); 4 transitions per detent (`ENC_TRANSITIONS` in `panel.c` for others) |
| 4 push buttons | K1, K2, K3, PTT, each to GND |
| Microphone module | **MAX9814** (with AGC) or MAX4466 at 3.3 V; a bare electret is far too weak for the ADC |

## Wiring

![Wiring](docs/images/wiring.svg)

| ESP32-S3 GPIO | Connects to | |
|---|---|---|
| 3V3 / GND | VCC / GND of the OLED, encoder and microphone | the other side of every button goes to GND |
| **8** | OLED **SDA** | bit-banged I2C |
| **9** | OLED **SCL** | |
| **5** | encoder **CLK** (A) | swap 5 and 6 if it turns the wrong way |
| **6** | encoder **DT** (B) | |
| **7** | encoder **SW** (push) | = K3 |
| **15** | **K1** | next field / cursor right |
| **16** | **K2** | previous field / cursor left; hold: cancel |
| **17** | **K3** | edit / confirm (saves) |
| **4** | **PTT** | transmit while held |
| **1** | microphone **OUT** | ADC1 channel 0, 0 to 3.1 V |
| **18** | audio **out** | PWM, 78 kHz carrier: an RC low-pass (for example 1 kΩ + 100 nF) and a small amplifier to a speaker or headphones |

All inputs use the internal pull-ups and are active low. GPIO 0, 3, 45 and 46 (strapping pins), 19 and 20 (USB) and 26–37
(flash, PSRAM) are not used. Pins are `#define`s in `firmware/src/panel.h` and `main.c`.

## Operation

![Screens](docs/images/screens.svg)

At power-up the radio receives (**RX**) until PTT is pressed. **SEND CQ** sends `CQ CQ CQ DE TANET-777 TANET-777 KN` at the
saved speed (top right shows **CQ**); PTT interrupts the call.

| | Browse (a field is underlined) | Edit (the field is inverted) |
|---|---|---|
| Encoder | select the next / previous field | change the value |
| K1 | next field | frequency: cursor one digit right (smaller step) |
| K2 | previous field | frequency: cursor one digit left; other fields: cancel |
| K2 held 0.8 s | – | cancel, back to the old value |
| K3 or encoder push | edit the field; on **SEND CQ**: send the CW call | confirm; the settings are written to the flash |

- **Frequency.** Its cursor moves over the 10 MHz, 1 MHz, 100 kHz, 10 kHz, 1 kHz, 100 Hz and 10 Hz digits. The radio follows the
  encoder while you turn it, and a cancel returns to the old frequency.
- **Mode.** CW → USB → LSB → AM → FM. In CW, PTT keys a plain carrier (a straight key).
- **WPM.** 5–40.
- **SEND CQ.** Sends the CW message again.
- **QO OFF / QO-100.** QO-100 tuning, see below.
- **RX, TX** (QO-100 only). The receive and transmit offsets in kHz. K1 and K2 move the cursor over the 100 kHz to 10 Hz digits.

### QO-100 tuning

To hear your own signal come back from the satellite, the downlink (10489.5–10490 MHz) has to reach the board at 2.4 GHz, for
example from an LNB whose local oscillator is changed to 8089.5 MHz. With **QO-100** selected:

- The frequency on the screen is the downlink: the dial plus 8089.5 MHz (`10489.777.00` for a dial of 2400.277 MHz).
- The board transmits at the dial plus the **TX** offset and receives at the dial plus the **RX** offset. The RX offset takes up
  the error of the LNB's oscillator, the TX offset that of the board's crystal.
- Holding PTT sends 200 ms of plain carrier (in every mode), then listens for 800 ms, and repeats. The return of each send
  arrives about 250 ms after it starts, inside the listening time. Released, the board receives as usual.

The times are `QO_SEND_TICKS` and `QO_LISTEN_TICKS` in `firmware/src/main.c`.

## Possible QO-100 operating setup

Not built or tested yet: an idea for a fully portable QO-100 station around this board.

**QO-100** (Es'hail-2) is a geostationary satellite at 25.9° E, launched in November 2018. It carries the first amateur radio
transponders in geostationary orbit, run together with AMSAT-DL, and it covers Europe, Africa, the Middle East and parts of
Asia and South America, Turkey included. Its narrowband transponder receives at 2400.050–2400.300 MHz and sends at
10489.550–10489.800 MHz, 8089.5 MHz higher. The satellite does not move in the sky, so fixed dishes work, and a station can hear
its own signal come back about a quarter of a second later.

![Possible portable QO-100 station](docs/images/qo100-station.svg)

**Receiver**
- **Antenna:** a dish.
- **LNB, modified.** A standard LNB multiplies its 25 MHz crystal by 390 to get its 9750 MHz local oscillator. Replace the
  crystal with a reference of (10489.5 − 2400) / 390 ≈ **20.742 MHz** (a crystal, or a TCXO / synthesizer injected in its place)
  and the oscillator moves to 8089.5 MHz. The downlink then comes out of the LNB at 2400.0–2400.5 MHz, inside the 13 cm band,
  where the board receives it in QO-100 tuning mode. The LNB still needs its DC supply on the coax and a DC block in front of
  the board.
- **Direct input to the ESP32.** The LNB feeds the module's RF line instead of its PCB antenna (WROOM-1U: the u.FL connector).
  With the module's shield lifted, the RX and TX paths could even be split.
- **Mini amplifier and speaker** on the audio output (GPIO 18).

**Transmitter**
- **Antenna:** a helix as the dish feed.
- **SKY** (Skyworks) PA module after the board; an **EDUP** Wi-Fi booster can follow it as a final stage. Wi-Fi boosters are
  built for short bursts: check their heating at continuous SSB / CW duty, and put a 2.4 GHz band-pass filter after the last
  stage.
- **ESP32** board, **SH1106** OLED module and the **microphone**, as in this repository.
- **Battery:** everything runs from one battery, with no PC, so the whole station can be carried.

## Build and flash

Requires [ESP-IDF v5.5](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/get-started/). The build uses its
toolchain, headers, ROM linker scripts and PHY library, but not its build system.

```sh
. ~/esp/esp-idf/export.sh
cd firmware
make                                  # build/rtx-sa.bin
make flash PORT=/dev/ttyACM0          # bootloader 0x0, partition table 0x8000, image 0x10000 (overwrites the flash)
```

Later updates only need the image: `esptool.py --chip esp32s3 --port /dev/ttyACM0 write_flash 0x10000 build/rtx-sa.bin`. The
settings live in sector `0x9000` (`nvs` partition). `esptool.py erase_region 0x9000 0x1000` returns to the defaults.

Build-time settings at the top of `firmware/src/main.c`:
- `CW_MESSAGE`
- the defaults for frequency, mode and WPM
- `OLED_SH1106`, the display type: 1 SH1106, 0 SSD1306 (either shows, only 2 pixels apart)
- `XTAL_PPB`, the crystal correction, e.g. `+23000` if the carrier is 55 kHz low at 2400 MHz
- the AM depth, the FM deviation, the SSB pilot carrier (`SSB_CARRIER`, off) and the SSB pause gate (`SSB_GATE`)
- the thermal model (`THERMAL`, `TH_*`).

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
| CW | the CQ call decodes; 15 and 20 WPM measured |
| USB | tone 1.0 kHz above the carrier; other sideband below −34 dB |
| LSB | tone 1.0 kHz below the carrier; other sideband −32 dB |
| SSB carrier | USB, two tones (700 and 1900 Hz) for 2 s, then 2 s of silence: carrier −45 dBc (PEP) with the tones, −38 dBc in the pauses, at the dial frequency; with espdr-tx's 5 % pilot and no gate it was −19 and −10 dBc. Third-order IMD about −30 dBc |
| AM | sidebands −8 / −11.5 dBc at ±1 kHz (about 65 % modulation; the asymmetry is the gain control's phase shift) |
| FM | Bessel lines at ±1, 2, 3, 4 kHz with the carrier nulled: modulation index 2.4, i.e. 2.4 kHz deviation |
| Timing | worst loop pass 21.3 µs of 25 µs with the display redrawing during USB; no overruns |
| Settings | written to and read back from the flash; frequency and WPM restored after a reset |
| QO-100 tuning | with PTT held: carrier 201 ms, then 867 ms off (21 ms to receiving, 800 ms listening, about 41 ms back to transmitting), a period of 1.07 s; the receiver runs 226 ms after the carrier starts, before the satellite's return (about 250 ms). Measured with a PlutoSDR and `tools/rx_debug.py`, without a satellite |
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
  src/oled.c        SSD1306 / SH1106 driver, non-blocking bit-banged I2C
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
