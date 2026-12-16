# Han's AI Box — firmware (ESP32-C3 Super Mini)

A voice-assistant "box" for a child (roughly 8–11). Han presses one physical
button, talks, and the box answers out loud with an animated face on a small
colour screen. It is a **thin client**: the ESP32-C3 captures microphone audio,
streams it to a LAN server over a WebSocket, and plays back the PCM the server
returns.

> **There is no speech recognition, no wake word and no language model in this
> firmware.** The microphone only streams while the talk button (or a tap on the
> talk control) is active, plus a short tail to catch the end of a sentence.

---

## 1. ⚠️ Status — written, NOT compiled for ESP32, NOT run on hardware

**This code has never been built with an ESP32 toolchain and has never been
flashed or run on hardware.** There is no ESP32 toolchain and no board in the
environment where it was produced.

What *was* executed here, on the host:

1. **Host syntax check** — every `.cpp` was compiled with the host `g++`
   `-std=gnu++20 -Wall -Wextra -fsyntax-only` against hand-written stub headers
   (`test/host/stubs/`) that mirror the real library APIs. All 8 translation
   units compile clean, no warnings. See [§9](#9-how-to-re-run-the-host-checks).
2. **Gesture unit test** — the pure interaction table (`src/gesture.cpp`) is
   compiled and run natively on the host; 43/43 (state, gesture, hit-region) →
   action cases pass. This is the highest-value verification available without
   hardware.
3. **Grep** — no functional STT / LLM / wake-word reference exists anywhere in
   `src/` or `include/` (only the deliberate "thin client" disclaimers).

Treat the first flash as a bring-up session, not a deployment. See
**[§7 What must be verified on first power-up](#7-what-must-be-verified-on-first-power-up)**.

---

## 2. Hardware

| Function | Part | Interface |
|---|---|---|
| MCU | ESP32-C3 Super Mini (ESP32-C3FN4, 4 MB flash) | — |
| Display | Waveshare 1.69" Touch LCD (ST7789V2, 240×280 IPS) | SPI + LEDC backlight |
| Touch | CST816S (I²C `0x15`, write `0x2A` / read `0x2B`) | I²C, polled |
| Mic | INMP441 (L/R → GND = left channel) | I²S standard mode |
| Amp | 8002A analogue-input class-AB | driven by SDM + RC filter |
| Power | 18650 + TP4056 + 3.3 V regulator | ADC divider on **GPIO3** (ADC1_CH3) |

The pin map is fixed in [`include/config.h`](include/config.h) and must not be
changed. Note the panel is 240(H)×280(V) but the controller's GRAM is
240×320, so a **y-offset of 20** is required — TFT_eSPI applies this
automatically once `TFT_HEIGHT=280` and `CGRAM_OFFSET` are defined (see
`ST7789_Rotation.h`).

**All 13 GPIOs are used; there is no spare pin.** The touch IRQ (`TP_IRQ`) is
deliberately *not* wired — the CST816S is polled.

### 2.1 CST816S init the firmware MUST write

| Reg | Name | Value | Why |
|---|---|---|---|
| `0xFE` | DisAutoSleep | `0x01` | The default (`0`) sleeps the chip after **2 s** and it then eats the first tap. Costs ~1.6 mA against the panel's own 41 mA. |
| `0xFC` | LongPressTime | `2` | **Default is 10 s**, unusable. 2 s. |
| `0xEC` | MotionMask | `0x01` | Bit 0 = EnDClick (enable double click). Bits 1–2 (EnConUD/EnConLR) stay **off** so a slide reports once instead of streaming repeats. |

Reading GestureID (`0x01`) clears it, so the firmware decodes it the moment it
is non-zero. Polled every `CFG_TOUCH_POLL_MS` (25 ms). The gesture engine is in
**hardware** — there is no swipe detection in firmware.

---

## 3. Design notes

### 3.1 Memory
A full 240×280 RGB565 framebuffer would be 134 400 bytes — a third of the
C3's SRAM. Instead **one reusable 240×40 sprite (19 200 bytes)** is drawn 7
times with a −40·k vertical offset and pushed band by band. `TFT_eSprite` clips
every primitive against its viewport, so off-screen coordinates are cheap
no-ops. The face, the **control strip, the volume HUD, the text pager and the
parent menu all draw through that same sprite** — there is no second buffer and
no framebuffer. (Clipping was verified against upstream `Sprite.cpp`:
`TFT_eSprite::drawPixel` early-outs outside `_vpX/_vpY/_vpW/_vpH`, which
`createSprite` sets to the sprite size; `fillRect`, `fillCircle`, `fillRoundRect`
and `drawString` all route through `drawPixel`/`drawFastHLine`.)

### 3.2 Audio output (no DAC on the C3)
The C3 has no DAC, so the waveform is produced by the 2nd-order sigma-delta
modulator on **GPIO20**, whose 1-bit PDM stream is averaged back to analogue by
the external 1 k / 10 nF RC (fc ≈ 15.9 kHz) before the 8002A. A gptimer fires
at exactly 16 kHz and its ISR pops the next sample from a lock-free SPSC ring
buffer and calls `sdm_channel_set_pulse_density()`.

| SDM parameter | Value | Why |
|---|---|---|
| carrier (`sample_rate_hz`) | 1 MHz | ≈62× oversampling of 16 kHz speech |
| density range | −128…127 (int8) | one arithmetic shift of a volume-scaled int16 |
| silence | density 0 | 50 % duty = mid-rail → no click when the buffer empties |

`audio::playLocalTone(freq, ms)` synthesises a short enveloped tone and pushes
it into the playback queue — this is the playful "hm?" when Han taps the mouth,
and it needs no server round trip.

### 3.3 Audio input
INMP441 in I²S standard (Philips) mode, master, **mono, 32-bit slots** at
16 kHz. `slot_mask` is forced to `I2S_STD_SLOT_LEFT` to match `L/R → GND`. The
24-bit sample is left-justified in the 32-bit slot, so the 16-bit PCM sent
upstream is `raw32 >> 16`.

### 3.4 Tasks (single core!)

| Task | Prio | Job |
|---|---|---|
| `net` | 3 | Wi-Fi state machine, WebSocket loop, TX/RX, status |
| `mic` | 2 | I²S capture → `g_capQ`, RMS for the local VAD |
| `spk` | 2 | `g_playQ` → SDM ring buffer (yields between frames) |
| `loop` | 1 | touch, button, battery, serial console, state machine, face |
| gptimer ISR | — | 16 kHz sample clock for the SDM |

All WebSocket traffic happens on the `net` task because arduinoWebSockets is
not thread-safe; other tasks post control messages through `net::send()`.

### 3.5 Protocol
See [`../docs/PROTOCOL.md`](../docs/PROTOCOL.md). Implemented exactly:

* up: `hello`, binary PCM16 frames, `speech_start` / `speech_end` /
  `barge_in` / **`cancel`** / **`repeat`** / `playback_done` / `status`;
* down: `state` / binary TTS / `text` / `level` / `error` / **`time`**.

`cancel` and `barge_in` are **different**: barge-in stops the box talking *and*
starts listening; cancel just stops and returns to idle. `repeat` is a server
round trip because the ESP32 cannot buffer a whole answer (10 s of 16 kHz PCM16
is 320 KB against 400 KB of total SRAM).

### 3.6 Behaviour — the interaction model
The full gesture → action table lives in the **pure** module
[`src/gesture.cpp`](src/gesture.cpp) (`gesture::decide(state, gesture, region,
menuHold)`). It has no Arduino dependency, so it is unit-tested on the host. The
CST816S does the recognition; `sensors.cpp` decodes the register and hit-tests
the point into a `gesture::Region`; `main.cpp` calls `decide()` and dispatches.

**Global**

| Gesture | Action |
|---|---|
| Slide up / down | Volume ±10 %, volume HUD for 1.5 s |
| Long press, bottom-right 60×60 corner | Parent menu (3 s hold) |
| Long press, elsewhere | Context action (stop / cancel / exit reading) |

**By state**

| State | Single click | Double click | Long press | Slide L/R |
|---|---|---|---|---|
| idle | start listening | repeat last answer | — | — |
| listening | end utterance, send | cancel | cancel | — |
| thinking | cancel turn | cancel turn | cancel turn | — |
| speaking | barge-in (stop + listen) | replay this answer | stop speaking | page text |
| reading | next page | replay audio | — | prev / next page |
| menu | activate item | — | exit menu | move selection |

**On-screen strip** (always visible; hidden gestures are bad for a child)

| Button | idle | speaking | reading |
|---|---|---|---|
| ⏮ repeat | replay last | replay this | prev page |
| 🎤 talk | start listening | **stop** (barge-in) | replay |
| 🔊 volume | volume HUD | volume HUD | next page |

The physical button (GPIO21) stays as **hold-to-talk** and always works — even
when the screen is busy or in reading mode. Touch adds tap-to-talk plus the
gesture accelerators.

> **Interpretation note.** `docs/TOUCH.md` gives two slightly different
> descriptions of the reading strip: the reading section says it swaps to
> **◀ / ⏮ / ▶**, while the on-screen-buttons table lists repeat/talk/volume
> with talk = "back to the face". This firmware follows the **◀ / ⏮ / ▶**
> version (matching the `ui/touch_ui.html` mockup). Leaving reading mode is
> done with a long press (context action) or by starting a new turn with the
> button.

### 3.7 Settings, the volume limit and the software clock
`settings.cpp` owns volume, **volume limit** (20–100 %, default 70 %),
brightness (10–100 %, default 60 %, driving LEDC PWM on `LCD_BL`/GPIO9),
language, **mute hours**, and session stats — all persisted in NVS (namespace
`hanbox`, the same one `net.cpp` uses).

* **Volume limit** caps what the 🔊 HUD can reach, so Han cannot turn the box to
  full. The stored volume is always clamped to the limit.
* **Mute hours** silence the box between two local times. Incoming TTS is
  dropped (not buffered) while muted.

**The clock, without an external call.** The ESP32-C3 has no RTC and we do
**not** make an NTP call to a public server — that would leak the household's
IP and wake pattern. Instead the server sends, on connect:

```json
{"type": "time", "epoch": 1765600000, "tz_offset_min": 660}
```

The box keeps the offset and runs a software clock from `millis()`. **If the
server never speaks, the clock stays invalid and mute hours FAIL OPEN** — the
box keeps working; it never silently stops.

### 3.8 Wi-Fi setup — captive portal, not an on-screen keyboard
A 240×280 screen cannot host a usable QWERTY keyboard, and v1 needed a serial
cable. Instead, at boot: if NVS holds no credentials, **or** the box cannot
connect within **15 s**, it raises an open AP named **`HanBox-Setup`** with a
captive portal (built-in `WebServer` + `DNSServer`). Alex joins it from his
phone, enters SSID + password, and the box writes them to NVS and reboots into
normal operation. The parent menu's **WiFi setup** item re-enters portal mode
(the serial `portal` command does too).

The portal uses the **ESP32 Arduino core's built-in** `WebServer`/`DNSServer` —
no third-party library, so nothing new to pin beyond the already-pinned
`platform = espressif32@8.0.0`.

### 3.9 Reading a long answer
When the answer text exceeds one page (word-wrapped at font 4), the face shrinks
to a **240×88 header** (still animating — the mouth keeps moving while the audio
plays), the text fills the area below it in child-legible font 4, and the strip
swaps to **◀ / ⏮ / ▶**. Paging is purely visual; the audio is unaffected.
Discrete pages, not continuous scroll — easier for a child and clean across the
banded renderer.

### 3.10 Playful touches
* **Tap an ear** (hit-tested against the ear blobs) → the ears wiggle.
* **Touch and hold the face** in idle → the eyes track the finger.
* **Tap the mouth** → a short local "hm?" (`audio::playLocalTone`), no server
  round trip.

---

## 4. Build & flash

### 4.1 Prerequisites
* [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/)
  (`pip install -U platformio`) or the PlatformIO IDE.
* An ESP32-C3 Super Mini on USB-C.
* The firmware is pinned to **`platform = espressif32@8.0.0`**
  (Arduino core 3.3.x). Arduino 2.x will **not** work — it lacks
  `driver/sdm.h` and `driver/i2s_std.h`.

### 4.2 Configure the network
The primary path is the **captive portal** (first boot). The compile-time
defaults in [`include/config.h`](include/config.h) are only a fallback for a
device that already has credentials, and can be set over the serial console:

```c
#define CFG_DEF_WIFI_SSID    "hanbox-lan"
#define CFG_DEF_WIFI_PASS    "changeme123"
#define CFG_DEF_SERVER_HOST  "192.168.1.10"
#define CFG_DEF_SERVER_PORT  8765
```

### 4.3 Build

```bash
cd firmware
pio run                 # compile
pio run -t upload       # compile + flash
pio device monitor -b 115200
```

If the port is not auto-detected:

```bash
pio run -t upload --upload-port /dev/ttyACM0     # Linux
pio run -t upload --upload-port /dev/cu.usbmodem*  # macOS
```

If the C3 will not enter download mode, hold **BOOT** while tapping **RST**,
release RST, then release BOOT. (`GPIO9`/`GPIO2`/`GPIO8` are strapping pins —
the backlight and I²S lines are only sampled at reset, so normal operation is
unaffected.)

### 4.4 Erase NVS (back to factory defaults)

```bash
pio run -t erase
```

---

## 5. Serial console (fallback)

Open the monitor at 115200 baud and type `help`:

```
show                     print network settings
settings                 print volume/brightness/mute/lang/clock
wifi <ssid> <password>   set WLAN credentials
server <host> <port>     set WebSocket server
save                     persist network settings to NVS
vol <0-100>              playback volume
bl  <0-100>              display backlight
lang <en|zh>             language
portal                   run the WiFi captive portal
reboot                   restart the box
```

`wifi` / `server` take effect after `save` + `reboot`.

---

## 6. Library dependencies

| Library | Constraint | Used for |
|---|---|---|
| `bodmer/TFT_eSPI` | `^2.5.0` | ST7789V2 panel, sprites, fonts |
| `links2004/WebSockets` | `^2.4.0` | WebSocket client (`WebSocketsClient`) |
| `bblanchon/ArduinoJson` | `^6.21.0` | JSON parsing on the RX path |

`WebServer`, `DNSServer`, `Preferences`, `WiFi`, `Wire` come from the Arduino
core (no extra dependency). Versions are deliberately wide constraints; pin
exact versions once a known-good combination is confirmed.

---

## 7. What must be verified on first power-up

**Nothing below has been executed.** Work through it in order.

### 7.1 Does it even compile?
- [ ] `platform = espressif32@8.0.0` still resolves and pulls Arduino core 3.3.x.
- [ ] **TFT_eSPI + ESP32-C3 + Arduino 3.x**: confirm `Processors/TFT_eSPI_ESP32_C3.h` compiles against the 3.x core. If not, try TFT_eSPI `master`.
- [ ] TFT_eSPI's build-flag config: confirm `USER_SETUP_LOADED` + `ST7789_DRIVER` + the pin/geometry flags are enough and no bundled `User_Setup.h` is picked up.
- [ ] `driver/sdm.h`, `driver/i2s_std.h`, `driver/gptimer.h` resolve.
- [ ] ArduinoJson v6 `deserializeJson(doc, (const char*)payload, len)` overload; the new `doc["epoch"] | 0U` / `doc["tz_offset_min"] | 0` expressions compile.
- [ ] `<WebServer.h>` and `<DNSServer.h>` resolve from the core.

### 7.2 Display
- [ ] Panel lights up, correct colours (**not inverted** — do not add `-DTFT_INVERSION_OFF`).
- [ ] **The image is vertically centred** (rowstart=20). If shifted by 20 px, the offset is wrong.
- [ ] No tearing/flicker beyond the acceptable band-by-band write.
- [ ] Backlight PWM on GPIO9 actually dims (Arduino 3.x `ledcAttach(pin,5000,8)` / `ledcWrite(pin,duty)`).
- [ ] Frame rate ≈20 fps at `CFG_FACE_FPS=15`.
- [ ] **Face geometry fits the 208 px face region** above the strip (head r=76 at y=116). If the head is clipped by the strip, adjust `CFG_FACE_*`.
- [ ] The control strip is legible and the three icons are recognisable at 80×72.

### 7.3 Audio output (SDM) — highest risk
- [ ] `sdm_new_channel()` succeeds on the C3 and accepts `sample_rate_hz = 1 000 000`.
- [ ] `gptimer` fires at 16 kHz; scope GPIO20.
- [ ] **Pitch**: play a known 1 kHz tone. Octave/fifth off ⇒ sample clock or `>>8` scaling wrong.
- [ ] **Level / no clipping**: trim `CFG_OUT_VOLUME_Q8` (default 200).
- [ ] **No idle whine/click**: density 0 at mid-rail; RC filter fitted.
- [ ] `playbackFlush()` silences within one sample period.
- [ ] `playLocalTone()` (mouth tap) is audible and pleasant.

### 7.4 Audio input (I²S / INMP441)
- [ ] `slot_mask = I2S_STD_SLOT_LEFT` selects the mic.
- [ ] `raw32 >> 16` gives sane levels (DC-offset removal if a bias shows up).
- [ ] `CFG_VAD_OPEN_RMS` (500) is a sensible threshold.

### 7.5 Touch / gestures — new in this revision
- [ ] `0x15` answers on I²C; chip-id at `0xA7` returns `0xB5`.
- [ ] The three init writes take (`0xFE=1`, `0xFC=2`, `0xEC=1`).
- [ ] **Single / double / long press** are reported; **double click** works (EnDClick).
- [ ] **Slides** report once per gesture (EnConUD/EnConLR left off) — if a slide repeats, the MotionMask is wrong.
- [ ] `LongPressTime=2` really fires at ~2 s, and the **corner hold opens the menu at 3 s** (firmware measures the extra second).
- [ ] **X/Y are correct** for a known tap: a tap at the top-left hits `Region::Face`, the bottom-right corner hits `Region::MenuZone`, the strip buttons hit `StripPrev/Talk/Volume`.
- [ ] **Hit-test vs. drawing**: the region that triggers an action matches the button the finger is on (the layout constants are shared, but confirm on the real panel).
- [ ] No missed gestures — the poll interval is 25 ms and GestureID is cleared on read.

### 7.6 Settings / clock / mute
- [ ] Volume, limit, brightness, language and mute survive a power cycle (NVS).
- [ ] The volume HUD clamps at the limit.
- [ ] `{"type":"time",...}` sets the clock; `settings` on the console prints a sane local time.
- [ ] Mute hours actually silence playback in-window, and **fail open** with no clock.

### 7.7 Captive portal
- [ ] With no stored SSID, `HanBox-Setup` appears and the phone auto-opens the sheet (DNSServer hijack).
- [ ] Submitting SSID + password writes NVS and reboots into STA mode.
- [ ] A stored-but-wrong password times out at 15 s and falls back to the portal.
- [ ] The menu's **WiFi setup** item and the serial `portal` command both re-enter it.

### 7.8 Power
- [ ] `analogReadMilliVolts(21) / 0.3197` matches a multimeter.
- [ ] Low-battery logging triggers below 3.4 V.
- [ ] The ADC reading does not sag during Wi-Fi TX bursts.

### 7.9 System
- [ ] Watchdog: confirm no spurious reboots (`esp_task_wdt_init` may return `ESP_ERR_INVALID_STATE`; the `esp_task_wdt_reconfigure` fallback handles it).
- [ ] Wi-Fi reconnect + backoff after the AP disappears and returns.
- [ ] `net::send()` → net-task TX path under barge-in and repeat.
- [ ] Heap stays stable over a long session.
- [ ] The answer text and the pager wrap legibly inside 240 px.

---

## 8. File map

```
firmware/
├── platformio.ini        build config + TFT_eSPI build flags
├── README.md             this file
├── include/
│   ├── config.h          pins, layout constants, tunables, defaults
│   ├── app.h             shared state / cross-module interfaces
│   ├── gesture.h         PURE interaction model (no Arduino) — host-testable
│   ├── display.h         panel + face + strip + HUD + pager + menu
│   ├── audio.h           I2S capture + SDM playback + local tone
│   ├── net.h             Wi-Fi + WebSocket + NVS config
│   ├── settings.h        volume/brightness/mute/lang/stats + clock
│   ├── wifi_setup.h      captive-portal provisioning
│   └── sensors.h         touch (gesture decode + hit-test) + battery
├── src/
│   ├── main.cpp          boot, state machine, gesture dispatch, console
│   ├── gesture.cpp       the gesture→action table (host unit-tested)
│   ├── display.cpp       banded renderer, face, strip, HUD, pager, menu
│   ├── audio.cpp         INMP441 capture, SDM + gptimer playback
│   ├── net.cpp           Wi-Fi backoff, WebSocket client, protocol
│   ├── settings.cpp      NVS persistence + software clock
│   ├── wifi_setup.cpp    captive portal (WebServer + DNSServer)
│   └── sensors.cpp       CST816S polling, hit-testing, battery ADC
└── test/host/
    ├── run_syntax.sh     host g++ -fsyntax-only pass over every .cpp
    ├── gesture_test.cpp  host unit test for gesture.cpp (43 cases)
    └── stubs/            hand-written stand-ins for the library headers
```

---

## 9. How to re-run the host checks

There is no ESP32 toolchain here, so these host checks are the verification
that *was* performed:

```bash
cd firmware/test/host

# 1. Syntax-check every translation unit against the stub headers.
./run_syntax.sh

# 2. Compile + run the pure gesture→action unit test.
g++ -std=gnu++20 -Wall -Wextra -I ../../include \
    ../../src/gesture.cpp gesture_test.cpp -o gesture_test && ./gesture_test

# 3. Confirm there is no STT / LLM / wake-word code.
grep -rniE "wake.?word|speech.recog|whisper|stt|language model|llm" ../../src ../../include
```

The stubs in `test/host/stubs/` are **not** the real libraries — they only
exist to give the host compiler the right signatures. They do not prove the
code links or runs on an ESP32.
