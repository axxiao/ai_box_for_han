# Touch interface — Han's AI Box

The display is a capacitive touchscreen and the controller has a **hardware gesture
engine**, so gestures cost nothing but an I2C read. This document defines what every
touch does.

## Why this matters more than it looks

The 8002A's volume pot is **exposed** — it comes through the enclosure and Han turns it
directly. So the touchscreen is *not* the only volume control, and an earlier version of
this document said it was. That reasoning is dead; what replaces it is a subtler one.

Two volume controls now sit in series, and **the firmware cannot read the knob**:

- The **pot** is an analog attenuator on the amp's input, downstream of everything. The
  ESP32 has no way to sense its position.
- The **firmware volume** is a digital gain applied before the audio leaves the chip.

Which means the percentage the screen shows is only *half* the truth. If Han turns the
knob to zero, the box is silent while the UI cheerfully displays "volume 70%". That is a
support call waiting to happen, so it is written down in the troubleshooting section
rather than left to be rediscovered.

**At assembly, set the pot to about 70% and leave it.** That gives the digital volume
headroom, so the amp is not clipping at full scale and the firmware still has range in
both directions. Treat the knob as a master trim Han can grab in a hurry, and the
on-screen control as the deliberate one.

---

## What the CST816S gives us for free

From the Waveshare register declaration. Register `0x01` (GestureID):

| Code | Gesture | | Code | Gesture |
|---|---|---|---|---|
| `0x00` | none | | `0x04` | slide right |
| `0x01` | slide up | | `0x05` | single click |
| `0x02` | slide down | | `0x0B` | double click |
| `0x03` | slide left | | `0x0C` | long press |

Plus `0x02` FingerNum, `0x03`/`0x04` X (12-bit), `0x05`/`0x06` Y (12-bit), `0xA7` ChipID
(`0xB5`), and a raw finger-down state for hit-testing buttons.

**The controller does the gesture recognition in hardware.** We do not have to detect
swipes in firmware — we read a byte. This is why the interaction model can be rich
without costing CPU on a single-core 160 MHz chip.

### Init sequence the firmware MUST write

| Reg | Name | Value | Why |
|---|---|---|---|
| `0xFE` | DisAutoSleep | `0x01` | Default is 0, which puts the chip in standby after **2 s** and it then misses the first tap. Costs ~1.6 mA against the panel's 41 mA — noise |
| `0xFC` | LongPressTime | `0x02` | **Default is 10 s**, which is unusable. 2 s |
| `0xEC` | MotionMask | `0x01` | Bit 0 = EnDClick, enables double-click detection. Leave EnConUD/EnConLR (bits 1-2) off so slides report once instead of repeating |

Poll at 25 ms (`CFG_TOUCH_POLL_MS`). Reading GestureID clears it, so handle it the
moment it is non-zero.

> The IRQ line (`TP_IRQ`) is **deliberately not wired**. Polling is enough and we have
> no spare GPIO. A v2 could wire it to enable wake-from-deep-sleep on touch.

---

## Screen layout

```
  240 px wide
 ┌──────────────────────┐
 │                      │
 │        FACE          │   y   0-207   the animated rabbit
 │      (208 px)        │               eyes, ears, mouth
 │                      │
 ├──────────────────────┤
 │  ⏮      🎤      🔊   │   y 208-279   control strip (72 px)
 │ repeat   talk   volume│               3 targets, 80 x 72 each
 └──────────────────────┘
```

The control strip is **always visible**. Hidden gestures are bad for a child — he
should be able to see what he can press. Gestures are accelerators for Alex.

In `speaking` state the middle button becomes **stop**. In `thinking` it becomes
**cancel**. In `reading` the strip becomes page controls.

---

## Gesture map

### Global — work in any state

| Gesture | Action |
|---|---|
| Slide up | Volume +10 %, volume HUD appears for 1.5 s |
| Slide down | Volume −10 % |
| Long press, **bottom-right 60 × 60 zone** | Open parent menu |
| Long press, anywhere else | Context action (stop / cancel) |

Volume steps are 10 % of a 0-100 % range, stored in NVS. The HUD is a bar across the
face with the percentage — big enough for Han to read at a glance.

### By state

| State | Single click | Double click | Long press | Slide L/R |
|---|---|---|---|---|
| **idle** | start listening | repeat last answer | — | — |
| **listening** | end utterance, send | cancel | cancel | — |
| **thinking** | cancel turn | cancel turn | cancel turn | — |
| **speaking** | barge-in: stop, start listening | replay this answer from the start | stop speaking | page the answer text |
| **reading** | next page | replay the audio | — | prev / next page |
| **menu** | activate item | — | exit menu | move selection |

> `cancel` and `barge-in` are different. Barge-in stops the box talking **and starts
> listening**. Cancel just stops and goes back to idle.

### On-screen buttons

Three fixed slots at x centres **44 / 120 / 196**. Their function depends on the state —
this table is the single source of truth, and the mockup and firmware both follow it.

| Slot | idle | listening | thinking | speaking | reading |
|---|---|---|---|---|---|
| **left** (44) | ⏮ repeat last answer | — | — | ⏮ replay this answer | ◀ previous page |
| **middle** (120) | 🎤 start listening | 🎤 end & send | ✕ cancel | ⏹ stop (barge-in) | ⏮ repeat the audio |
| **right** (196) | 🔊 volume HUD | 🔊 volume HUD | 🔊 volume HUD | 🔊 volume HUD | ▶ next page |

The volume HUD is always on the right so it is in the same place every time — a child
should not have to hunt for it.

---

## Reading a long answer

Answers can run past what fits on 240 × 280. When the reply text is longer than one
page:

- The face shrinks to a **240 × 88 header** (still animating — it stays alive)
- The text occupies **240 × 192**, word-wrapped, in a large child-legible font
- The control strip swaps to **◀ / ⏮ / ▶** — previous page, repeat the audio, next page
  (see the slot table above)
- Slide left/right or tap ◀/▶ to page
- **The audio is not affected** — paging is purely visual. If Han pages ahead of the
  speech, that is fine; the mouth keeps animating in the header
- Text is drawn with the built-in **font 4**; word-wrap and page count are computed from
  the real font metrics at runtime, so the page count depends on the answer length

The box does **not** scroll continuously. Discrete pages are easier for a child to
follow and avoid a scrolling artifact across the banded renderer.

---

## Parent menu

Opened by a **3 s long press in the bottom-right corner**. Han is unlikely to find it;
if he does, nothing in here is destructive.

| Item | Values | Default |
|---|---|---|
| Volume limit | 20-100 % | 70 % |
| Brightness | 10-100 % | 60 % |
| Mute hours | off, or start/end time | off |
| Language | English / 中文 | English |
| WiFi setup | starts the captive portal | — |
| Session stats | turns today, turns since reset | — |
| Reset | clears stats and volume | — |
| Exit | — | — |

- **Volume limit** caps what the 🔊 HUD can reach, so Han cannot turn it to full.
- **Mute hours** silences the box between two times. Needs the clock — see below.
- **Brightness** drives LEDC PWM on `LCD_BL` (GPIO9), which the design already has.

### The clock, without an external call

Mute hours need wall-clock time. The ESP32-C3 has no RTC and I am **not** adding an
NTP call to a public server — that leaks the household's IP and wake pattern to a
third party, which cuts against the whole point of this build.

Instead the **server sends the time** on connect:

```json
{"type": "time", "epoch": 1765600000, "tz_offset_min": 660}
```

`tz_offset_min` is +660 for Australia/Melbourne (AEDT). The box keeps the offset and
runs its own software clock from `millis()`. If the server is unreachable, mute hours
simply do not apply — fail open, so the box never silently stops working.

### WiFi setup — captive portal, not an on-screen keyboard

A 240 × 280 screen cannot host a usable QWERTY keyboard. Instead:

- If there are no stored credentials, or the box fails to connect within 15 s at boot,
  it starts an AP named **`HanBox-Setup`**
- Alex connects from his phone; a captive portal asks for SSID + password
- Credentials go to NVS and the box reboots into normal operation

The parent menu's "WiFi setup" item re-enters portal mode. This removes the serial-cable
dependency the v1 firmware had.

---

## Playful touches

Small things that make it feel alive and cost almost nothing:

- **Tap an ear** (hit-test against the on-screen ear regions) → the ears wiggle and the
  eyes track the touch point for a moment
- **Touch and hold the face** in idle → the eyes follow the finger
- **Tap the mouth** → the box makes a short "hm?" sound without a server round trip

These matter for a child's device. A box that only responds to a button press is an
appliance; one that notices being poked is a pet.

> The **physical** rabbit ears were cut from the enclosure (Han is 10). The on-screen
> face still has ears, because the rabbit is the family mascot and a cartoon face is a
> different thing from a cutesy plastic shape. If you want the face to lose them too,
> it is a few lines in `display.cpp` — say the word.

---

## If it misbehaves

Written down because these are the ones that look like software faults and aren't.

| Symptom | Almost always | What to do |
|---|---|---|
| **Silent, but the screen shows a volume percentage** | The amp's knob is at zero. The firmware can't read it, so it happily reports a digital volume that has no effect | Turn the knob up. This is the first thing to check, not the last |
| **Distorted or crackly at high volume** | The pot is above the ~70% assembly setting, so the amp is clipping at full scale | Back the knob off; keep digital volume as the fine control |
| **First tap after a blank screen does nothing** | Correct behaviour — the tap is deliberately swallowed to wake the panel, so it can't also start a recording | Tap again. Only the talk button wakes *and* acts |
| **Touch dead entirely** | Screen may be blanked by the 3-minute energy saver, or the CST816S is in auto-sleep | Any touch should wake it; if not, that's a real fault — check `DisAutoSleep` was written at init |
| **Hiss with no audio playing** | The 8002A is class AB with its own noise floor | Set volume to 0 on the serial console and listen — if the hiss survives, it is the amp, not the ESP32 |

## Firmware structure

| Concern | Where |
|---|---|
| I2C polling, gesture decode, hit-testing | `sensors.cpp` |
| Volume state, NVS persistence, mute hours | new `settings.cpp` |
| HUD, control strip, text pager, menu rendering | `display.cpp` |
| Gesture → action mapping, state machine | `main.cpp` |
| Captive portal | new `wifi_setup.cpp` |

`display.cpp` must keep rendering in **240 × 40 bands** — the control strip, HUD, text
and menu all draw through the same banded sprite. Do not allocate a second buffer; a
full 240 × 280 RGB565 framebuffer is 134 KB and there is not room for one, let alone two.
