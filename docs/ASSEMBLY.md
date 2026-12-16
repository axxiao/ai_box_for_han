# Assembly — Han's AI Box

Build it on the bench first. Do not put anything in the box until the audio path
works — debugging a soldering fault through a 2.4 mm wall is miserable.

All coordinates below are millimetres from the **bottom-front-left outside corner**
of the body. +X = right, +Y = back, +Z = up.

---

## Internal layout

```
 SIDE VIEW (looking from the right, front is on the left)

  z=86 ┌─────────────────────────┐  ← top wall (2.4)
       │  ▢ mic port             │     mic recess: x 15-35, y 18.5-33.5
       │  ┌───────────────────┐  │
       │  │  display module   │  │     y 2.4-6.9, z 38.5-79.6
       │  └───────────────────┘  │
       │                         │
       │   electronics deck      │     z 24-83.6  (ESP32, amp, TP4056, reg)
  z=24 ├─────────────────────────┤  ← internal shelf (2.0)
       │   ▓▓ 18650 ▓▓▓▓▓▓▓▓▓▓   │     z 2-22, cell y 10-28.6
   z=2 ├─────────────────────────┤  ← floor (2.0)
       │      speaker cavity     │     y 2.4-7.4, z 8-36
       └─────────────────────────┘
        y=0                    y=48
```

> ⚠️ **SUPERSEDED — do not build to these numbers.** The diagram above and the table
> below describe the **retired** parametric enclosure (76 × 48 × 86 mm, portrait). The
> current enclosure is Alex's `cad/ai_box.FCStd` (119 × 98 × 51.5 mm, landscape), and
> its internal coordinates have not been mapped into this document yet. The build
> *order* and the assembly reasoning further down still apply; the coordinates do not.

| Feature | Position |
|---|---|
| Speaker driver (28 mm) | centre x=38, z=22, sits at y 2.4-7.4 |
| Display module | x 21.4-54.6, z 38.5-79.6, in the front recess |
| 18650 cell | x 3.2-72.7, y 10-28.6, z 2-20.6 — lies along X |
| Internal shelf | z 22-24, from y 8.5 to the back |
| Mic (INMP441) | under the top wall, in the recess at x 15-35, y 18.5-33.5 |
| USB-C opening | back plate, z 30 (align with the TP4056 connector) |
| Power switch | back plate, z 60 |
| Screw bosses | x 6 and 70, screw axes at z 5 and 80.6 — anchored to the floor and top wall |

---

## Build order

### 1. Print and dry-fit

Print the two parts. Before wiring anything:

- [ ] The display module drops into the front recess and the visible area lines up
      with the window (the lip at the bottom should catch its lower edge)
- [ ] The 18650 slides into the bay from the back and stops against the rib
- [ ] The back plate screws down onto all four bosses with M2.5 x 10 mm

If the cell does not fit, your cell is a different length — the battery bay is the
18.5 × 70 mm cylinder in `cad/ai_box.FCStd`; adjust that feature.

### 2. Power path — on the bench, no MCU

- [ ] TP4056 `B+` / `B-` to the cell (via a JST-PH pigtail if you have one)
- [ ] Verify **~4.1 V** at TP4056 `OUT+` with a multimeter
- [ ] TP4056 `OUT+` → power switch → regulator `VIN`
- [ ] Verify **3.30 V ± 0.05 V** at the regulator output across the full battery range
      — check it at 4.2 V *and* at 3.5 V. **If it sags at 3.5 V you have an AMS1117
      and you need a different regulator** (see `docs/POWER.md`)
- [ ] Add the 1000 µF + 100 nF across the 3V3 rail

> Do not connect the ESP32 yet.

### 3. ESP32 bring-up

- [ ] 3V3 to the ESP32 `3V3` pin (**not** `5V`), GND common
- [ ] Flash a blink sketch, confirm it enumerates over USB-C
- [ ] Confirm WiFi connects and the RSSI is sane

### 4. Display and touch

- [ ] Wire per `docs/WIRING.md` — note `LCD_RST` and `TP_RST` both go to the ESP32 `EN`
- [ ] `LCD_BL` to GPIO9
- [ ] Run the TFT_eSPI example, confirm 240x280 with the correct **y-offset of 20**
      (the ST7789V2's internal RAM is 240x320; without the offset the image is shifted)
- [ ] Confirm touch responds over I2C at address `0x15`, chip ID `0xB5`
- [ ] **Write the three CST816S init registers** (`0xFE = 0x01`, `0xFC = 0x02`,
      `0xEC = 0x01`) — see `docs/WIRING.md`. Skip these and the touch feels broken:
      taps get swallowed after 2 s, and long-press needs 10 seconds
- [ ] Print every gesture code from register `0x01` to serial and check each one fires:
      slide up/down/left/right, single click, double click, long press
- [ ] Confirm a tap on each control-strip button hits the right target (x centres 44,
      120, 196 in the strip at y 208-279)
- [ ] Confirm slide up/down actually moves the volume and the HUD appears
- [ ] Confirm the 3 s long press in the bottom-right 60 x 60 zone opens the parent menu

### 5. Audio in

- [ ] INMP441: `VDD` 3V3, `GND`, `SCK`→GPIO2, `WS`→GPIO8, `SD`→GPIO10, **`L/R`→GND**
- [ ] Capture 16 kHz mono and dump samples to serial
- [ ] Tap the mic — you should see the waveform move. Silence should be quiet but
      not zero (there is always some noise floor)

### 6. Audio out

- [ ] Build the RC filter: GPIO20 → 1 kΩ → node → 10 nF to GND → 100 nF → 8002A `IN+`
- [ ] 8002A `VCC` with 100 µF + 100 nF right at the module
- [ ] Speaker to `OUT+` / `OUT-`

> ⚠️ **The 8002A output is BTL. Neither speaker terminal is ground.** Do not ground
> either side, and do not let a speaker terminal touch the enclosure or any shielding.

- [ ] Play a test tone. It should be recognisable speech, not a hiss or a buzz
- [ ] If you hear a high-pitched whine: the SDM carrier is leaking — check the 10 nF
      is actually to ground and the 100 nF is in series to the amp
- [ ] If you hear mains hum: the 100 nF DC block is missing or reversed

### 7. Server

- [ ] Bring up `server/` per its README, confirm the self-test passes
- [ ] Point the firmware at the server's LAN IP
- [ ] One full turn: press button → speak → hear the reply

### 8. Final assembly

- [ ] Battery sense divider (100 kΩ / 47 kΩ) to **GPIO3** — calibrate against your meter. **Not GPIO21**, which has no ADC on the C3
- [ ] Talk button on **GPIO21** (moved off GPIO3 to free its ADC)
- [ ] Mount the speaker behind the grille — foam tape around the rim seals it to the
      front wall, which noticeably improves the low end
- [ ] Mount the ESP32 and the amp on the shelf with foam tape
- [ ] Mount the mic in the top-wall recess, **port facing up** (the INMP441's port is
      on the underside of its package)
- [ ] Mount the TP4056 and regulator to the inside of the back plate, aligning the
      USB-C connector with the plate opening
- [ ] Fit the display: insert from inside, seat it on the lip, and secure the top edge
      with a dab of hot glue or a strip of tape
- [ ] Screw the back plate down
- [ ] Charge it, check nothing gets hot, then hand it over

---

## Things that will bite you

| Symptom | Cause |
|---|---|
| ESP32 browns out when the speaker is loud | Regulator too small, or missing the 1000 µF bulk cap. You need ≥ 1.5 A |
| Boot loops when the mic is connected | The mic is on GPIO9 (a strapping pin). Move it to GPIO10 |
| Image shifted or wrapping on the display | Missing the ST7789V2 y-offset of 20 |
| Display works, touch does not | I2C pull-ups missing, or the CST816S is at a different address |
| Loud hiss under all audio | SDM carrier not filtered — check the 10 nF to GND |
| Hum even in silence | Missing 100 nF DC block before the amp |
| Amp gets very hot | Class AB at high volume. Normal, but keep the vents clear |
| Cell only lasts a couple of hours | Speaker at full volume plus WiFi. See the runtime table in `docs/POWER.md` |

---

## Not modelled in the enclosure (v2 candidates)

Be aware of what you are improvising:

- **No mounting bosses for the PCBs.** The ESP32-C3 Super Mini has no mounting holes
  at all, so foam tape is genuinely the right answer here. The amp and TP4056 could
  take screws in a v2
- **No acoustic sealing ring around the speaker.** Foam tape by hand
- **No strain relief for the battery wires**
- **The back plate is flat.** A recessed lip so it sits flush would look better
