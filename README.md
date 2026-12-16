# Han's AI Box 🐰

A voice assistant box for Han. He presses a button, asks a question, and it answers
out loud with an animated face. Built by Alex; Han is the only user.

Everything runs on the home LAN. No cloud, no accounts, no data leaving the house.

```
        ┌──────────────────────────┐         ┌────────────────────────────┐
        │  Han's AI Box            │  WiFi   │  LAN server                │
        │                          │◄───────►│                            │
        │  ESP32-C3 Super Mini     │  PCM16  │  Whisper  →  Hermes        │
        │  ├ I2S mic   (INMP441)   │  16 kHz │  profile "han"  → Piper    │
        │  ├ SDM audio (→ 8002A)   │         │                            │
        │  ├ 1.69" 240x280 display │         │  all local, nothing leaves │
        │  ├ CST816S touch         │         │  the LAN                   │
        │  └ 18650 + TP4056        │         └────────────────────────────┘
        └──────────────────────────┘
```

**The box is a thin client.** The ESP32-C3 has 400 KB of SRAM and a single 160 MHz
core — it cannot run speech recognition or a language model, and it does not try.
It captures audio, streams it, plays back the reply, and animates a face.

---

## Two findings that shaped this design

### 1. The ESP32-C3 has no DAC

You listed an 8002A — an **analog**-input amplifier. The classic ESP32 has a built-in
DAC; the C3 does not. So there is no "just wire the amp to a pin".

The C3 *does* have a **4-channel sigma-delta modulator (SDM)**, which is a PDM output
you can low-pass into a real analog signal. So:

```
GPIO20 ──[1kΩ]──┬──[10nF]──GND      fc ≈ 15.9 kHz, kills the SDM carrier
                └──[100nF]── 8002A IN+
```

Two passives and it works. No extra module. `docs/WIRING.md` has the full detail.

### 2. Your 3.3 V regulator is probably the wrong part

The AMS1117-3.3 — the most common "3.3 V converter" module — has a **~1.2 V dropout**.
It needs ≥ 4.4 V in to hold 3.3 V out. A single 18650 gives you **3.0-4.2 V**. It would
be out of regulation for the entire discharge curve.

You need a **buck-boost** module (or a low-dropout LDO like an AP2112K). This is the
single most likely thing to waste your weekend — see `docs/POWER.md`.

> **Update after testing on the real board:** a 18650 wired straight to the Super
> Mini's **5V pin works** — its onboard LDO is a low-dropout part, so the dropout
> argument above applies only to an *external AMS1117*, not to the board's own
> regulator. The **current** headroom (~500 mA) is the risk that remains: keep the
> 1000 µF bulk cap, and put a protection/charge board (TP4056) between the cell and
> the board. See the top of `docs/POWER.md`.

---

## What's in here

| Path | What it is | State |
|------|-----------|-------|
| `docs/WIRING.md` | Full pin map, connection tables, tied-pin decisions | ✅ complete |
| `docs/POWER.md` | Power budget, regulator analysis, protection parts | ✅ complete |
| `docs/PROTOCOL.md` | WebSocket protocol between box and server | ✅ complete |
| `docs/TOUCH.md` | **Full touch/gesture interaction spec** | ✅ complete |
| `docs/BOM.md` | What you have, what's missing, upgrade paths | ✅ complete |
| `docs/ASSEMBLY.md` | Build order and internal layout | ✅ complete |
| `cad/build_enclosure.py` | **Source of truth** for the enclosure | ✅ builds, verified |
| `cad/verify.py` | Printability + fit checks | ✅ 47/47 pass |
| `cad/preview.py` | Headless software renderer | ✅ renders |
| `cad/*.stl` | Body and back plate | ✅ watertight, printable |
| `cad/han_ai_box.FCStd` | **FreeCAD document** — open and edit it | ✅ 22/22 round-trip verified |
| `cad/han_ai_box.FCMacro` | FreeCAD macro that builds and saves the FCStd | ✅ runs headless |
| `cad/verify_fcstd.py` | Reopens the FCStd and checks the shapes | ✅ 22/22 pass |
| `cad/fc_export_stl.py` | Exports the FCStd shapes to STL for cross-checking | ✅ |
| `cad/han_ai_box.scad` | OpenSCAD mirror for editing | ⚠️ not rendered — see below |
| `ui/face_states.html` | The five face states, live | ✅ renders |
| `ui/touch_ui.html` | **The six touch screens, live** | ✅ renders |
| `firmware/` | ESP32-C3 PlatformIO project | ⚠️ see status |
| `server/` | LAN voice bridge (Whisper → Hermes → Piper) | ⚠️ see status |

---

## Enclosure

```
   ╭───────────────────╮
   │  ▢ mic port       │   top wall, front-left
   │                   │
   │  ┌─────────────┐  │
   │  │   display   │  │   1.69" 240x280, front face
   │  └─────────────┘  │
   │                   │
   │      ◦ ◦ ◦        │   speaker grille, 19 x 2.5 mm holes
   │     ◦ ◦ ◦ ◦       │
   ╰───────────────────╯
     76 x 48 x 86 mm
```

- **Body** — 76 × 48 × 86 mm, 47.2 cm³, ~59 g PLA. Prints back-face-down, no supports.
- **Back plate** — 76 × 2.4 × 86 mm, ~18 g. Carries the USB-C and switch cutouts.

No ears. Han is 10 — the cutesy rabbit ears were cut. If you ever want them back, set
`WITH_EARS = True` at the top of `cad/build_enclosure.py`: the ear part, its alignment
pegs and the matching sockets in the top wall all return together, and `verify.py`
switches its checks to match.

> **A bug this caught.** The first version of this enclosure unioned the back-plate
> screw bosses in *before* the cavity was cut, so the cavity simply erased them — the
> back plate had nothing to screw into. The original check suite missed it because it
> only tested the plate's holes, never the body's bosses. Running the model through
> FreeCAD surfaced it. The bosses are now added **after** the cavity cut, anchored to
> the floor and top wall so they are not floating islands, flush with the back opening,
> and drilled with horizontal (Y-axis) pilot holes. `verify.py` now has four dedicated
> checks per boss so it cannot regress.

Internal layout: 18650 in a vented bay at the bottom, an internal shelf above it,
electronics deck on the shelf, display in a recessed window at the front, speaker
behind the grille at the front-bottom, mic under the top-wall port.

**Mic on top, speaker at the front-bottom** — maximum acoustic separation, which is
what stops the box hearing itself.

### Regenerating

```bash
cd /home/alex/projects/han-ai-box
.venv/bin/python cad/build_enclosure.py   # writes the STLs
.venv/bin/python cad/verify.py            # 47 checks, must all pass
.venv/bin/python cad/preview.py           # writes the preview PNG
```

All dimensions live in the **EDIT THESE** block at the top of `build_enclosure.py`.
Measure your actual parts and adjust — especially `CELL_L`, which differs between
protected (69.5 mm) and unmodified (65 mm) 18650s.

### The FreeCAD document

`cad/han_ai_box.FCStd` is a real FreeCAD document. Open it directly — no conversion,
no import step. It contains two `Part::Feature` objects, `han_ai_box_body` and
`han_ai_box_back`, as valid closed solids.

It is generated by `cad/han_ai_box.FCMacro`, which is a faithful port of
`build_enclosure.py` and runs **both** from the FreeCAD GUI (Macro → Macros → Execute)
and headlessly under `freecadcmd`. To change a dimension, edit the PARAMETERS block in
the macro and re-run — the document is rebuilt from scratch and re-saved each time.

The macro was run headlessly here to produce the committed `.FCStd`, and the result was
verified by reopening it from disk:

```bash
freecadcmd cad/verify_fcstd.py            # 22 checks on the saved document
freecadcmd cad/fc_export_stl.py /tmp/out  # export its shapes for cross-checking
```

> **Printing from FreeCAD — one caveat.** FreeCAD's STL export tessellates the thin
> back plate (2.4 mm with 2.8 mm holes) into a mesh with **4 degenerate triangles**,
> which is not perfectly manifold. The solid itself is valid and closed — this is a
> FreeCAD triangulation limitation, not a geometry error, and Bambu Studio repairs it
> without complaint. If you want a guaranteed-clean mesh, **print the STLs in `cad/`**
> (produced by manifold3d, verified watertight) and use the FCStd for editing.

**Keeping the three models in sync.** `build_enclosure.py` is the source of truth.
`han_ai_box.FCMacro` and `han_ai_box.scad` are hand-maintained mirrors — if you change
a dimension, change it in all three and re-run `verify.py` and `verify_fcstd.py`.

---

## Design decisions worth knowing

| Decision | Why |
|---|---|
| **Push-to-talk button, no wake word** | A wake word means a live mic in a child's room 24/7. A button means it listens only when he chooses. Also: better battery, and obvious to a child when it is listening |
| **Thin client, not on-device AI** | The C3 physically cannot. And keeping the model on the LAN box means you can upgrade it without touching the toy |
| **Kid safety enforced server-side** | The ESP32 is not a trust boundary. Turn caps, content filtering and logging all live on the server |
| **Banded rendering, no full framebuffer** | 240×280 RGB565 is 134 KB — a third of the C3's SRAM. The firmware renders in 240×40 strips (19 KB) |
| **All 13 GPIOs used** | There is no spare pin. Every "nice to have" in `BOM.md` costs a pin |
| **Mic on the top wall** | Omnidirectional MEMS mic; top placement maximises distance from the speaker and reduces feedback |
| **No ears** | Han is 10. The cutesy rabbit ears were cut — one flag in `build_enclosure.py` restores them |
| **Touchscreen is the volume control** | The 8002A's volume pot is sealed inside the enclosure. Once the back plate is on there is no other way to change volume — so the touch interface is not a luxury, it is the only control the device has |
| **Persistent control strip, not hidden gestures** | Hidden gestures are bad for a child. Han should be able to *see* what he can press; the gestures are accelerators for Alex |
| **Captive portal, not an on-screen keyboard** | A 240 × 280 screen cannot host a usable QWERTY keyboard. Phone-based setup is better for everyone |
| **Server sends the time, no NTP** | An NTP call would leak the household's IP and wake pattern to a third party, which defeats a fully local build. The server hands over the clock on connect |

---

## Touch interface

The display is a **capacitive touchscreen with a hardware gesture engine** — slide
up/down/left/right, single click, double click and long press are all decoded on the
CST816S itself. The firmware reads one byte; no swipe detection runs on the ESP32.

```
 ┌──────────────────────┐   ⏮ repeat  ·  🎤 talk  ·  🔊 volume
 │        FACE          │   Persistent 72 px strip — visible, not hidden
 │      (208 px)        │
 ├──────────────────────┤   Gestures (accelerators):
 │  ⏮      🎤      🔊   │     slide ↑↓      volume ±10 %
 └──────────────────────┘     double-click  repeat last answer
                              tap while talking  interrupt it
                              hold bottom-right 3 s  parent menu
```

Also in here: a volume HUD, paged reading view for long answers, a parent menu (volume
limit, brightness, mute hours, language, WiFi setup, stats), and small playful touches
— tap an ear and it wiggles.

Full detail in `docs/TOUCH.md`; live mockups in `ui/touch_ui.html`.

---

## Honest status

**Verified by actually running it:**

- **Enclosure** — 47/47 checks pass (`cad/verify.py`), both STLs watertight, correct
  volume, fit the A1 mini, holes confirmed open by point containment, and a rendered
  preview inspected visually
- **FreeCAD document** — `cad/han_ai_box.FCStd` was generated with real FreeCAD 0.21.2
  (run headlessly via `freecadcmd`), then **reopened from disk and checked**: 22/22 pass.
  Both shapes come back as valid, closed `Solid`s with volumes matching the Python build
  to **0.09%**. The full 47-check suite was then run against STLs *exported from the
  FCStd*, which proves the FreeCAD document is the **same part**, not merely a similar one
- **Server** — **36/36 unit tests OK and 35/35 self-test checks pass**, re-run
  independently by me after the touch work, not just reported by the author. The
  self-test drives full sessions, a barge-in turn, `repeat`, `cancel` and the `time`
  handshake, and asserts every message type in `docs/PROTOCOL.md` was exercised.
  Transcript logs confirmed `0700` dir / `0600` files, never written to `~/family-vault`
- **Firmware gesture logic** — **43/43 host test cases pass**. The gesture → action
  decision function was deliberately extracted as a pure function with no Arduino
  dependencies, so the whole interaction model in `docs/TOUCH.md` — every state, every
  gesture, every hit region — is actually executed and asserted on the host, not just
  eyeballed
- **Firmware syntax** — 8 translation units pass `g++ -fsyntax-only -std=gnu++20
  -Wall -Wextra` against hand-written stub headers
- **Firmware pin map** — every one of the 13 pins matches `docs/WIRING.md` exactly
- **Firmware has no STT/LLM/wake word** — grepped; the only hits are comments saying so
  and `gptimer`, which is a hardware timer
- **The SDM audio path is architecturally correct** — checked against Espressif's ESP32-C3
  docs: `sdm_config_t` field names and `sdm_new_channel` / `sdm_channel_enable` /
  `sdm_channel_set_pulse_density` signatures all match, the docs *explicitly document*
  a 1 MHz sample rate example (which is what `CFG_SDM_CARRIER_HZ` uses), and the docs
  prescribe exactly this design: *"SDM has no DMA... you can update the density in a
  timer's callback"* — which is what the gptimer ISR does
- **Face and touch mockups** — render correctly in a real browser

**Not verified — you will find out first:**

- **The main firmware has still never been compiled.** The ESP32-C3 toolchain now exists
  (PlatformIO + `espressif32` in `.venv-pio`), but `firmware/` itself has only ever been
  checked with a host `g++ -fsyntax-only` pass against hand-written stub headers — that
  proves the C++ is internally consistent, *not* that the library APIs match.
  `firmware/README.md` §7 lists ~15 specific things to check. The bring-up tests below
  are separate minimal projects and do **not** prove the main firmware builds
- `cad/han_ai_box.scad` is a **hand-written mirror** of the Python builder and has not
  been opened in OpenSCAD. I downloaded OpenSCAD to render it, but executing a downloaded
  binary needs your consent and did not get it. The Python is the source of truth.
  (The FreeCAD macro, by contrast, *has* been run — see above.)
- The server's real **LLM and Whisper** backends are wired and unit-constructed but not
  executed — Whisper's `base.pt` is cached but the package is not installed. **Piper is
  now installed and has been run** (`.venv-tts`), so that backend's approach is proven,
  though the server itself has not called it

## Bring-up status — verified on real hardware

All four peripherals were brought up individually on the actual board. This is the
strongest evidence in the project: not a build, not a mock, but the hardware answering.

| Subsystem | Test project | Result |
|---|---|---|
| Chip / flash | — | was **completely unflashed**; now boots clean |
| Microphone (INMP441) | `firmware/mic_test` | **works** — live audio, 145x level swing |
| Audio out (8002A) | `firmware/tone_test`, `firmware/voice_test` | **works** — 1 kHz tone, and spoken "Hello, I am Toby" |
| Display (ST7789V2) | `firmware/display_test` | **works** — colour bars and idle screen |
| Touch (CST816S) | `firmware/display_test` | **works** — chip ID `0xB5`, touch at (108,128) |

Two real faults were found and fixed along the way:

- **The board arrived completely unflashed** — no valid image at all, which presented as
  a 2.7 s reset loop. Diagnosis in `docs/BOARD.md`.
- **The INMP441's `L/R` pin was floating.** An unstrapped INMP441 enables no output
  channel and tri-states its data line, which is electrically indistinguishable from "no
  mic connected". See `firmware/mic_test/README.md` and `docs/WIRING.md`.

`firmware/bench_idle` silences the board; every test is reflashable individually.
Note the audio tests use **PWM**, not the SDM path the main firmware specifies — SDM
needs ESP-IDF 5.x, which the stock `espressif32` platform does not provide.

**Known soft spots in the firmware** (the author flagged these; I did not verify them):

- SDM volume constant `CFG_OUT_VOLUME_Q8 = 200` is a guess — expect to tune it
- `CFG_VAD_OPEN_RMS = 500` needs tuning against the real mic gain
- TFT_eSPI on ESP32-C3 with Arduino core 3.x is an untested combination; you may need
  TFT_eSPI master rather than the released version. **The display bring-up test sidesteps
  this entirely — it drives the same panel with `Adafruit_ST7789`, which compiled and ran
  on the C3 first try.** Switching the main firmware to Adafruit is a viable escape hatch
  if TFT_eSPI fights you
- ~~Panel y-offset~~ — **settled on real hardware**: `init(240, 280)` renders correctly
  on the actual panel, so the 20-row GRAM offset is right
- **Touch** — partially settled. Chip ID `0xB5` reads back, the three init writes are
  accepted, and a real touch decoded to a plausible (108, 128) on the 240x280 panel.
  **Still untested: the gesture engine.** The test freezes on touch-*down*, so no gesture
  code ever fires. Swipes, double-click and long-press need a test that waits for release
- **Captive portal** never exercised against a real phone — DNS hijack, NVS write and
  reboot are untested
- **NVS persistence** of volume/limit/brightness/language/mute across a power cycle is
  untested, as is the software clock driven by the server's `time` message
- **Text pagination** metrics were computed against the stub's `textWidth`, so the real
  font-4 metrics — and therefore the page counts — will differ on the panel

---

## Build order

1. Read `docs/POWER.md` and sort out the regulator — **before buying anything else**
2. Buy the missing parts in `docs/BOM.md` (~$20-30)
3. Print the three parts, dry-fit them, check the display and cell actually fit
4. Wire it on the bench first (`docs/WIRING.md`), before it goes in the box
5. Bring up the server (`server/README.md`) and confirm it works with the fake client
6. Flash the firmware, confirm WiFi + the face, then audio in and out
7. Assemble per `docs/ASSEMBLY.md`

## Open questions for you

- **Han's age** — I designed for roughly 8-11 (voice-first, simple vocabulary, no
  reading required). If he is younger, cut the on-screen text; if older, add it
- Which 3.3 V regulator do you actually have? Everything downstream depends on it
- Do you want the server on the Mac mini M5 Pro, or a dedicated always-on box? The
  Pi Zero 2 W is too slow for real-time STT+LLM+TTS
