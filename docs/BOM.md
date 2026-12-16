# Bill of materials — Han's AI Box

Prices are rough AUD, mid-2026, Melbourne. AliExpress for modules, Jaycar/Altronics
if you want it today. Your existing parts are marked ✅.

---

## What you already have

| # | Part | Qty | Status | Notes |
|---|------|-----|--------|-------|
| 1 | ESP32-C3 WiFi Super Mini | 1 | ✅ | 13 usable GPIOs. All 13 are used by this design |
| 2 | 1.69" touch LCD (from the duck) | 1 | ✅ | Waveshare ST7789V2 + CST816S, 240x280, 4-wire SPI + I2C |
| 3 | 3.3 V regulator converter | 0 | ❌ **not needed** | The Super Mini's own low-dropout LDO runs from a single 18650 — verified on hardware. An *external* AMS1117 would still not work (1.2 V dropout); see `POWER.md` |
| 4 | INMP441 I2S MEMS mic | 1 | ✅ | L/R tied to GND = left channel |
| 5 | 8002A amp **+ speaker** module | 1 | ✅ | Alex's actual part: *"8002A Audio Amplifier and Speaker Module, 3W Mono, 90dB SNR, Compatible with ESP32, Arduino"*. Analog input, BTL output, **onboard volume trim-pot** (confirmed). Includes a speaker, so no separate driver is needed |
| 6 | 18650 Li-ion cell | 1 | ✅ | Protected cells are ~69.5 mm — the enclosure assumes protected |

### About the 8002A module Alex actually bought

Listing title: *"8002A Audio Amplifier and Speaker Module, DAC Speaker, 3W Mono Class D
Power Amp Board, 90dB SNR, Compatible with ESP32, Arduino"*. Three things in that
title need correcting before anyone designs to it:

- **"Class D" is wrong.** The 8002A is **class AB**. That is not pedantry — class AB
  wastes more power as heat and gets warm at volume, so a power/thermal budget built
  on a "class D" claim will be optimistic. `POWER.md` already budgets it as class AB;
  keep it that way.
- **"DAC Speaker" is marketing.** The 8002A has an **analog input** and no I2S/DAC
  input, so the SDM → RC filter → `IN+` path is still required. Do not plan on feeding
  it a digital stream.
- **"and Speaker Module" is useful news.** It ships with its own speaker, so a separate
  28 mm driver is not needed — but the enclosure then has to fit the *module's* speaker
  and board, not a bare driver. Confirm the module's real dimensions against
  `cad/ai_box.FCStd` before printing.

**Confirmed on the physical part:** it has an **onboard volume trim-pot, and the pot is
exposed — it comes through the enclosure and Han turns it directly.** An earlier version
of this BOM assumed it would end up sealed inside; it does not, so drop that reasoning
wherever it appears. The consequence is two volume controls in series, with the firmware
unable to read the knob — see `TOUCH.md` for the rule (set it ~70% at assembly for
clipping headroom) and the trap it creates (knob at zero = silent while the screen still
shows a percentage).

**Still true of any 8002A:** the output is **BTL — neither speaker terminal is ground.**
Grounding either side, or bolting the speaker to a metal chassis, destroys the amp.

---

## MUST BUY — the build does not work without these

| Part | Qty | ~AUD | Why |
|------|-----|------|-----|
| **Speaker driver, 8 Ω 2 W, 28 mm** | 0 | — | **Not needed** — Alex's 8002A module ships with its own speaker. Only buy one if you separate them or the bundled driver doesn't fit |
| **TP4056 charger module with DW01 + FS8205 protection, USB-C** | 1 | $2-4 | Charge + over-charge + over-discharge + over-current. Buy the one that *lists* DW01/FS8205 — the plain "TP4056 only" board has no over-discharge cutoff and will destroy the cell |
| **Slide power switch, SPDT, ~13 x 7 mm body** | 1 | $1-2 | Fits the back-plate cutout. No software "off" — Han needs a physical switch |
| **Electrolytic cap 1000 µF 10 V** | 1 | $1 | Bulk on the 3V3 rail — absorbs WiFi TX bursts |
| **Ceramic cap 100 nF** | 4 | $1 | 3V3 rail, mic, amp, SDM filter |
| **Electrolytic cap 100 µF 10 V** | 1 | $1 | Right at the 8002A VCC pins |
| **Resistor 1 kΩ** | 1 | — | SDM low-pass, series |
| **Capacitor 10 nF** | 1 | — | SDM low-pass, to GND (fc ≈ 15.9 kHz) |
| **Capacitor 100 nF (DC block)** | 1 | — | **Between the RC filter and 8002A IN+.** Skip this and you inject DC into the amp and it hums |
| **Resistor 100 kΩ + 47 kΩ** | 1 each | — | Battery sense divider to **GPIO3 (ADC1_CH3)** |
| *optional:* **MAX17048 fuel gauge** | 1 | $3 | Real fuel gauging over I2C, better than a divider. **Not required** — see WIRING.md |
| **Resistor 4.7 kΩ** | 2 | — | I2C pull-ups for the touch controller. **Not 10 kΩ** — see WIRING.md |
| **M2.5 x 10 mm self-tapping screws** | 4 | $2 | Back plate to bosses |
| **Hookup wire, 26-30 AWG solid core** | — | $3 | Solid core is much easier to route in a fixed build |
| **Heat-shrink assortment** | — | $2 | Li-ion + speaker wiring |
| | | **~$20-30** | |

---

## SHOULD BUY — quality of life

| Part | Qty | ~AUD | Why |
|------|-----|------|-----|
| JST-PH 2.0 connector + pigtail | 1 | $2 | Proper battery connector instead of soldering the cell in |
| 18650 holder (single, PCB mount or wire) | 1 | $2 | So the cell is replaceable |
| Thin double-sided foam tape | — | $3 | Retain the display module, stop the cell rattling |
| Micro-USB / USB-C breakout for the TP4056 | 1 | $2 | Lets you mount the charge port cleanly in the back plate |
| **MAX98357A I2S class-D amp** | 1 | $5 | Optional upgrade — see below |

---

## Upgrade path: replace the 8002A with a MAX98357A

The 8002A is class AB. It works, and the SDM + RC filter approach is proven, but:

| | 8002A + SDM | MAX98357A |
|---|---|---|
| Idle draw | ~8 mA | ~2 mA |
| Efficiency | ~50% | ~90% |
| Parts needed | amp + R + 2× C + pot | amp only |
| Audio quality | mediocre (8-bit SDM) | good (true 16-bit I2S) |
| Cost | ✅ already have it | $5 |

Swapping needs **one extra GPIO** (I2S DOUT), and this design uses all 13. You would
have to give something up — the easiest is dropping `LCD_BL` PWM dimming (tie the
backlight to 3V3 and save GPIO9), or dropping the touch controller (save GPIO0/GPIO1)
and using the button only.

**Recommendation: build v1 with the 8002A.** It costs nothing extra and validates the
whole pipeline. Upgrade later if Han actually uses it daily.

---

## Deliberately NOT included

| Part | Why not |
|------|---------|
| SD card | No spare GPIO. Also: nothing to store — it is a thin client |
| NeoPixel / RGB LED | No spare GPIO. The display already does expressions |
| Second microphone | GPIO2/8/10 are the only I2S-capable set left, and they are taken. A second mic would need a stereo I2S config on the same pins — possible, but adds complexity for little gain at this size |
| Wake-word module | Push-to-talk only, by design. See `PROTOCOL.md` |
| Camera | Not requested, no spare GPIO, and a camera in a child's room is a different conversation |
