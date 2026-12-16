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
        │  ├ 1.69" 240x280 display │         │  Whisper + Piper: local    │
        │  ├ CST816S touch         │         │  Hermes LLM: CLOUD ⚠️      │
        │  └ 18650 + TP4056        │         └────────────┬───────────────┘
        └──────────────────────────┘                      │
                                                          ▼
                                            openrouter.ai → DeepSeek
                                            (+ Brave/Tavily for search)
```

**The box is a thin client.** The ESP32-C3 has 400 KB of SRAM and a single 160 MHz
core — it cannot run speech recognition or a language model, and it does not try.
It captures audio, streams it, plays back the reply, and animates a face.

### What actually leaves the house

An earlier version of this README said "all local, nothing leaves the LAN". **That was
wrong**, and it is worth being precise about because a privacy claim is only useful if
it is true.

**The audio never leaves. The words do.**

| Step | Runs where | Leaves the LAN? |
|---|---|---|
| Mic → PCM | ESP32 | No |
| PCM transport | WebSocket over the LAN | No — same subnet only |
| Speech-to-text | Whisper, local CPU | **No** |
| Turning text into an answer | `hermes` → **OpenRouter → DeepSeek** | ⚠️ **Yes — every utterance** |
| Web search | OpenRouter's Brave/Tavily | ⚠️ **Yes — the search query** |
| Answer → speech | Piper, local | No |
| Clock | server, no NTP | No |
| Transcript log | server disk, `0600` | No |

Three things follow, and none of them should be buried:

1. **Every question Han asks is processed by a third party.** Whisper is local, so the
   raw audio stays home — but the resulting text, the last six turns of conversation,
   and the system prompt are all sent to OpenRouter to be answered. That is a cloud
   brain behind a local ear and a local mouth.
2. **The system prompt sends his name and age.** It opens with *"You are Tuobi … who
   lives inside Han's little AI box. Han is 10 years old."* — which contradicts the very
   same prompt's rule that search queries must never contain his name or age. Search
   queries are indeed clean; the prompt itself is not. If that matters, replacing "Han"
   with "a ten-year-old" removes it, at the cost of Tuobi speaking to him by name.
3. **Transparency beats a slogan.** "Local where it matters, cloud where it does not"
   is the honest description. The parts that keep the house private — no NTP, no
   telemetry, audio never on the wire, transcripts never in `~/family-vault` — are real
   and still true.

**The way to make the claim actually true** is a local model. `llm.backend` is already a
single switch (`hermes` → `openai` pointed at llama.cpp or Ollama on the planned M5
mini); at that point the whole path is genuine, and the only remaining egress is search,
which is a deliberate exception Alex approved.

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
| `cad/ai_box.FCStd` | **Source of truth** for the enclosure — edit this in FreeCAD | ✅ Alex's redraw, 115 features |
| `cad/fc_export_stl.py` | Exports every solid in the FCStd to STL | ✅ |

> The original parametric enclosure (`build_enclosure.py`, `han_ai_box.scad`,
> `han_ai_box.FCMacro`, `han_ai_box.FCStd`, the body/back STLs, `preview.py`,
> `verify.py`, `verify_fcstd.py`) has been **retired** — Alex redrew the box in
> FreeCAD and `ai_box.FCStd` is now authoritative. The old files remain in git
> history if they are ever wanted. Retirement means the enclosure currently has
> **no mesh verifier**: `verify.py`'s 47 checks were specific to the two-part
> body/back-plate design and do not describe this one.
| `ui/face_states.html` | The five face states, live | ✅ renders |
| `ui/touch_ui.html` | **The six touch screens, live** | ✅ renders |
| `firmware/` | ESP32-C3 PlatformIO project | ⚠️ see status |
| `server/` | LAN voice bridge (Whisper → Hermes → Piper) | ⚠️ see status |

---

## Enclosure

`cad/ai_box.FCStd` is the reference — open it rather than reading a sketch here.

- **Body** — **119.0 × 98.0 × 51.5 mm** envelope, landscape. Fits the A1 mini
  (180 × 180 × 180) with room to spare. Measured from the feature parameters in
  `cad/ai_box.FCStd`, not from a mesh.
- **Internal pockets** read out of the model: an **18.5 × 70 mm** cylinder for the
  18650 bay, a **76 × 89 mm** cavity for the display module, 2 mm side walls at
  77 × 35 mm, and a **66 × 7.5 × 22 mm** slot that looks like the speaker opening.
- **Two-part split** and screw positions are whatever `cad/ai_box.FCStd` does now —
  see the note above; the old 76 × 48 × 86 body and back plate are retired.

⚠️ **Not yet verified as a mesh.** The envelope and pockets above come from the
FreeCAD feature parameters. Nothing has tessellated this model, so watertightness,
wall thickness below nozzle width, and whether the two halves actually close are all
unproven. Run `cad/fc_export_stl.py` under `freecadcmd`, then slice it.

No ears. Han is 10 — the cutesy rabbit ears were dropped early on and the redraw has
none either. The old `WITH_EARS` toggle in `build_enclosure.py` went with the retired
model; if you ever want ears, they are a two-feature addition to the FCStd.

> **A bug this caught** (retired model — kept because the lesson is general). The first
> version unioned the back-plate screw bosses in *before* the cavity was cut, so the
> cavity simply erased them and the back plate had nothing to screw into. The check
> suite missed it because it only tested the plate's holes, never the body's bosses.
> Interior additions must be unioned **after** the cavity cut, anchored to a wall so
> they are not floating islands, and pilot-drilled — in whatever model you build next,
> including the FCStd.

Internal layout, as read from the model: the 18650 sits in a cylindrical bay
(18.5 × 70 mm), the display occupies a 76 × 89 mm cavity behind the front window, and
the speaker fires through a 66 × 7.5 × 22 mm slot. Mic and amplifier placement are not
identifiable from the feature parameters alone — open the FCStd and confirm before
drilling or soldering anything.

**Keep the mic and the speaker apart** — maximum acoustic separation is what stops the
box hearing itself. In the retired layout they sat at opposite ends; check the FCStd
keeps them separated rather than assuming it does.

### Editing and exporting

`cad/ai_box.FCStd` is the model — open it in FreeCAD, change what you need, save.

```bash
# export every solid to STL, ready to slice
freecadcmd cad/fc_export_stl.py cad/stl
```

### The FreeCAD document

`cad/ai_box.FCStd` opens directly in FreeCAD — no conversion, no import step. It is a
normal Part-workbench document: 115 features, 67 solids, built from boxes, cylinders
and boolean cuts, so every dimension is editable in the tree.

It replaced an earlier parametric Python enclosure. That model (and its macro, OpenSCAD
mirror, STLs, previewer and two verifiers) is retired; it is still in git history if you
ever want to compare, but edit `ai_box.FCStd` from here on.

⚠️ **Export, then check the mesh.** FreeCAD's tessellation is coarser than a CAD
kernel's and can emit a few degenerate triangles on thin walls — Bambu Studio repairs
those silently, but verify the triangle count and volume before trusting a mesh for
anything dimensional.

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
| **No ears** | Han is 10. The cutesy rabbit ears were cut, and the FreeCAD redraw has none either |
| **Two volume controls, deliberately** | The 8002A's pot is exposed and Han turns it directly; the firmware also applies a digital volume. They are in series and the firmware cannot read the knob — so the on-screen percentage is only half the truth, and a knob at zero means silent while the screen says otherwise. Set the pot ~70% at assembly for clipping headroom and treat it as a master trim |
| **Persistent control strip, not hidden gestures** | Hidden gestures are bad for a child. Han should be able to *see* what he can press; the gestures are accelerators for Alex |
| **Captive portal, not an on-screen keyboard** | A 240 × 280 screen cannot host a usable QWERTY keyboard. Phone-based setup is better for everyone |
| **Server sends the time, no NTP** | An NTP call would leak the household's IP and wake pattern to a third party. The server hands over the clock on connect. Note this is only one egress out of several — the LLM itself is cloud, see "What actually leaves the house" above |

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

- **Enclosure** — ❌ **not verified.** `cad/ai_box.FCStd` is Alex's FreeCAD redraw and
  is the source of truth, but it has not been tessellated, so printability is unproven.
  The retired parametric model's 47/47 checks and watertight STLs no longer apply to it.
- **Enclosure dimensions** — read from the FCStd feature parameters (119 × 98 × 51.5 mm,
  115 features, 67 solids), which is exact for the parameters but says nothing about
  whether the resulting solid is manifold.
- **FreeCAD document** — ⚠️ the *retired* `cad/han_ai_box.FCStd` was generated with real
  FreeCAD 0.21.2 and reopened from disk to check (22/22). That proof belonged to the old
  model and does not transfer to `ai_box.FCStd`, which was drawn in the GUI and has not
  been round-trip checked or meshed here.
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
- `cad/ai_box.FCStd` has **not been tessellated or sliced** since Alex redrew it. Its
  dimensions are read from the feature parameters; printability, wall thickness and
  whether the halves close are all unproven. The retired Python builder's verification
  does not carry over.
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
