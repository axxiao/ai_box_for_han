# Building and flashing the firmware

Status: **builds, fits, flashes, boots and runs.** The display driver was
replaced (see below), and the firmware now reaches its captive portal and stays
there. Everything here was established by real builds and real hardware.

## Final state

```
=== Han's AI Box  fw 0.1.0  device han-box-01 ===
Thin client: mic -> WebSocket -> server -> TTS -> speaker
[set] vol=70/70 bright=60 lang=0 mute=0
[touch] CST816S chip id = 0xB5 (expect 0xB5)
[wifi] starting captive portal AP "HanBox-Setup"
[wifi] portal at http://192.168.4.1/
```

Flash 40.6% of 3 MB, RAM 18.5%. Three real bugs were found and fixed to get
here; all three only surface on hardware.

## Toolchain

```bash
uv venv .venv-pio --python 3.12     # or python3.12 -m venv
uv pip install --quiet platformio
```

`platform = espressif32@8.0.0` in `platformio.ini` **is** valid — the registry has
moved on past 6.x (9.0.0 is current). It pulls ~4.1 GB of toolchains into
`~/.platformio/packages`. First build ~340 s; subsequent builds ~3 s.

```bash
PIO=/home/alex/projects/han-ai-box/.venv-pio/bin/pio
sg dialout -c "$PIO run -t upload --upload-port /dev/ttyACM1"
```

`sg dialout` is needed because `/dev/ttyACM1` is `root:dialout 660` and a shell
session that predates the `usermod -aG dialout` does not carry the group.

## Two bugs found and fixed

### 1. `ADC_ATTEN_DB_12` does not exist (compile error)

```
src/sensors.cpp:54: error: 'ADC_ATTEN_DB_12' was not declared in this scope
```

The code gated on `ESP_ARDUINO_VERSION_MAJOR >= 3` and used `ADC_ATTEN_DB_12`
for core 3.x. That is an **ESP-IDF** enum name; the Arduino `adc_attenuation_t`
enum is `ADC_0db / ADC_2_5db / ADC_6db / ADC_11db` on **both** core 2.x and 3.x.
No version gate is needed. Fixed to a plain `ADC_11db`.

The host stub (`test/host/stubs/Arduino.h`) had invented the same wrong name,
which is why the `g++ -fsyntax-only` check passed while the real build failed.
The stub has been corrected to match the real header.

### 2. The image does not fit the default partition (silent boot failure)

First flash "succeeded" and the board then did this forever:

```
E esp_image: Image length 1338992 doesn't fit in partition length 1310720
E boot: OTA app partition slot 0 is not bootable
E boot: OTA app partition slot 1 is not bootable
E boot: No bootable app partitions in the partition table
```

**PlatformIO reported `Flash: 98.7%` — it was really 102%.** The percentage is
computed from the ELF, not from the `.bin`, so it under-reports. Always compare
`firmware.bin` against the app partition size directly.

Fixed with `board_build.partitions = huge_app.csv`: one 3 MB app partition
instead of two 1.25 MB OTA slots. OTA is not needed because we flash over USB.

## The display driver: TFT_eSPI replaced with Adafruit

**TFT_eSPI does not work on ESP32-C3 + Arduino core 3.x.** Both available
versions were verified on hardware:

**TFT_eSPI 2.5.43** (the last release, from 2023, before core 3.x existed):

```
Guru Meditation Error: Core 0 panic'ed (Store access fault)
MCAUSE : 0x7   MTVAL : 0x00000010            <- store to null + 0x10

disp::begin() at display.cpp:598
 -> TFT_eSPI::init() at TFT_eSPI.cpp:704
   -> writecommand() at TFT_eSPI.cpp:982
     -> begin_tft_write() at TFT_eSPI.cpp:81      <- SET_BUS_WRITE_MODE
```

`SET_BUS_WRITE_MODE` is `*_spi_user = ...`, and `_spi_user` is derived from
`REG_SPI_BASE(SPI_PORT)` in `Processors/TFT_eSPI_ESP32_C3.h`. Under IDF 5.x that
macro no longer resolves, so the pointer is NULL. This matches
espressif/arduino-esp32#10908: *"REG_SPI_BASE(SPI_PORT) evaluates to 0x00000000,
spi_cmd becomes a null pointer, leading to a crash."*

**TFT_eSPI master (16e3759)** fixes the null pointer but then hangs:

```
E task_wdt: Task watchdog got triggered. loopTask (CPU 0)
   at TFT_eSPI::writecommand() TFT_eSPI.cpp:986
```

It spins in `SPI_BUSY_CHECK` — `while (*_spi_cmd & SPI_USR)` — because the SPI
transfer never completes.

### The replacement

`include/tft_compat.h` drives the panel with **Adafruit ST7789 + GFX** while
presenting the slice of the TFT_eSPI API that `display.cpp` actually uses.
`display.cpp` itself is unchanged apart from its one `#include` — the drawing
code is all `fillCircle` / `fillRect` / `fillRoundRect`, which Adafruit_GFX
provides natively.

Adapted surface (`TFT_eSprite` derives from `GFXcanvas16`):

| TFT_eSPI | Adafruit |
|---|---|
| `createSprite(w,h)` | canvas is fixed at `CFG_DISPLAY_W x CFG_BAND_H`; call records only |
| `fillSprite(c)` | `fillScreen(c)` |
| `pushSprite(x,y)` | `tft.drawRGBBitmap(x, y, getBuffer(), W, H)` |
| `drawString(s,x,y,font)` | `setCursor` + `print`, with TL/TC/TR datum centring |
| `textWidth(s,font)` | `getTextBounds()` |
| font 2 / font 4 | text size 2 (16 px) / size 3 (24 px) |

**Known cosmetic differences:** the built-in 5x7 font scaled up does not match
TFT_eSPI's smooth fonts, so glyph shapes differ and text metrics shift slightly
— which moves the paging break points and exact centring. Switching to Adafruit
FreeFonts would close most of that gap.

### A watchdog bug this uncovered

With the display working, boot then died at 10.4 s with
`task_wdt: loopTask (CPU 0)`. `wifi_setup::runPortal()` blocks in a `for(;;)`
serving the captive portal, and `ensureConnectedOrPortal()` waits up to 15 s for
WiFi — **neither fed the task watchdog**, which `initWatchdog()` subscribes
`loopTask` to. So the box rebooted itself every 10 s while the user was trying
to type credentials into a phone. Both loops now call `esp_task_wdt_reset()`.

## What is confirmed working

- Compiles clean and links (Flash 40.6% of 3 MB, RAM 18.5%)
- Flashes and boots; prints its banner and device id
- Loads settings from NVS (`vol=70/70 bright=60 lang=0 mute=0`)
- **I2C + touch controller: `CST816S chip id = 0xB5`** — correct
- **Display initialises** through the Adafruit adapter — no fault, no hang
- Reaches the captive portal and stays there (correct with no stored credentials)

## Still to check on hardware

- **What the face actually looks like.** The renderer runs without fault, but
  nobody has visually confirmed the panel. Glyph shapes, text metrics and
  therefore the paging break points will differ from the TFT_eSPI design,
  because the fonts are approximated with the built-in 5x7 scaled up.
- **The WiFi + server round trip.** The box is sitting in its portal. Joining a
  network and reaching the voice server has not been exercised — and the server
  is not running yet anyway.
- **SDM audio.** Compiled and linked, never heard. PWM audio was proven
  separately in `firmware/voice_test`.

## Minor known issue

`E task_wdt: esp_task_wdt_init(517): TWDT already initialized` at boot — the
watchdog is initialised twice (once by the core, once by `initWatchdog()`). It
recovers via `esp_task_wdt_reconfigure()`, so it is harmless, but should be
tidied.