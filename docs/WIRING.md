# Wiring — Han's AI Box

**Board:** ESP32-C3 Super Mini (ESP32-C3FN4, 160 MHz RISC-V, 400 KB SRAM, 4 MB flash)
**Display:** Waveshare 1.69" Touch LCD Module — ST7789V2, 240x280, 4-wire SPI + CST816S touch on I2C
**Mic:** INMP441 I2S MEMS
**Amp:** 8002A (analog input, BTL output)

---

## Pin budget reality check

The ESP32-C3FN4 has 22 GPIOs, but on the Super Mini **GPIO11-17 are consumed by the
onboard SPI flash** and **GPIO18/19 are the USB-C D-/D+ pair**. That leaves exactly
**13 usable pins**: GPIO0-10, GPIO20, GPIO21.

This design uses **all 13**. There is no spare GPIO. If you want to add anything later
(SD card, second button, NeoPixel), something must be dropped.

---

## Pin map

| GPIO | Signal | Direction | Notes |
|------|--------|-----------|-------|
| GPIO0  | `TP_SDA`     | I/O  | Touch I2C data. **4.7 kΩ** pull-up to 3V3 |
| GPIO1  | `TP_SCL`     | I/O  | Touch I2C clock. **4.7 kΩ** pull-up to 3V3 |
| GPIO2  | `I2S_BCLK`   | out  | INMP441 SCK. **Strapping pin** — harmless here |
| GPIO3  | `VBAT_SENSE` | in   | **ADC1_CH3** battery divider (100 kΩ / 47 kΩ) |
| GPIO4  | `LCD_CLK`    | out  | Display SPI clock. Default hardware SPI SCK |
| GPIO5  | `LCD_DC`     | out  | Display data/command |
| GPIO6  | `LCD_DIN`    | out  | Display SPI MOSI. Default hardware SPI MOSI |
| GPIO7  | `LCD_CS`     | out  | Display chip select |
| GPIO8  | `I2S_WS`     | out  | INMP441 WS/LRCK. **Strapping pin** — harmless here. Onboard LED shares this net |
| GPIO9  | `LCD_BL`     | out  | Backlight, LEDC PWM for dimming. **BOOT strapping pin** — only sampled at reset |
| GPIO10 | `I2S_DIN`    | in   | INMP441 SD (mic data) |
| GPIO20 | `SDM_AUDIO`  | out  | Sigma-delta audio → RC filter → 8002A |
| GPIO21 | `BTN_TALK`   | in   | Push-to-talk button to GND. Internal pull-up. **No ADC** — fine for a button |

> **Why the I2C pull-ups are mandatory, and why 4.7 kΩ and not 10 kΩ.** I2C is
> open-drain: every device on the bus can only pull a line *low*, and nothing can drive
> it high — the pull-up resistor is the only thing that returns it to 3V3. No resistor,
> no bus. Its value trades rise time (`t_r ≈ 0.8473 · R · C_bus`) against the current
> drawn while the line is held low. `sensors.cpp` runs this bus at **400 kHz fast mode**,
> where the I2C spec caps the rise time at **300 ns**:
>
> | Pull-up | Max C at 100 kHz | Max C at 400 kHz | Current when low |
> |---|---|---|---|
> | 2.2 kΩ | 536 pF | 161 pF | 1.50 mA |
> | **4.7 kΩ** | 251 pF | 75 pF | 0.70 mA |
> | 10 kΩ | 118 pF | **35 pF** | 0.33 mA |
> | 45 kΩ (ESP32-C3 internal) | 26 pF | 8 pF | 0.07 mA |
>
> 10 kΩ only meets 400 kHz if the *entire* bus is under ~35 pF, which is optimistic for
> two devices plus a connector — at a realistic 50 pF it gives 424 ns, and at 100 pF,
> 847 ns. 4.7 kΩ is the standard value and has real margin. The ESP32-C3's internal
> pull-ups are 45 kΩ (datasheet R_PU) and far too weak to substitute; `Wire.begin()` does
> not enable them in any case.
>
> **The SPI clock needs no pull-up.** `LCD_CLK` (GPIO4) is push-pull — the ESP32-C3
> actively drives SCK both high and low, so there is nothing to pull up. A resistor there
> would only burn ~0.33 mA whenever the clock sits low.

**Not broken out / unusable:** GPIO11-17 (GPIO11 is `VDD_SPI`, GPIO12-17 are the flash
SPI lines — `SPIHD`, `SPIWP`, `SPICS0`, `SPICLK`, `SPID`, `SPIQ`), GPIO18/19 (USB D-/D+).

> **JTAG trade-off:** GPIO4-7 are the ESP32-C3's JTAG pins (TMS/TDI/TCK/TDO). Putting the
> display SPI on them means **JTAG debugging is unavailable** on this build. That is fine
> here — the firmware uses USB CDC serial for logging, and `ARDUINO_USB_CDC_ON_BOOT=1` is
> set in `platformio.ini` — but do not expect to attach a JTAG probe later without moving
> the display.
>
> GPIO4/5/6/7 are also the board's **default hardware SPI pins** (SCK/MISO/MOSI/SS), so
> this is the natural assignment and needs no GPIO-matrix remapping.

### Tied, not driven

| Module pin | Connect to | Why |
|---|---|---|
| `LCD_RST` | ESP32 `EN` (reset) | Saves a GPIO. Display resets with the MCU |
| `TP_RST`  | ESP32 `EN` (reset) | Same |
| `TP_IRQ`  | *not connected* | We poll the CST816S over I2C. Saves a GPIO |

> Trade-off: tying `LCD_RST` to `EN` means the ESP32 cannot reset the panel
> independently. If the display ever wedges, a full MCU reset clears it. Fine for v1.

---

## Connection table

### Display module (Waveshare 1.69")

| Module pin | ESP32-C3 pin |
|---|---|
| `VCC`     | 3V3 |
| `GND`     | GND |
| `LCD_DIN` | GPIO6 |
| `LCD_CLK` | GPIO4 |
| `LCD_CS`  | GPIO7 |
| `LCD_DC`  | GPIO5 |
| `LCD_RST` | EN |
| `LCD_BL`  | GPIO9 |
| `TP_SDA`  | GPIO0 |
| `TP_SCL`  | GPIO1 |
| `TP_RST`  | EN |
| `TP_IRQ`  | — |

Module current: **41.3 mA @ 3.3 V** (measured, per Waveshare). Touch chip I2C address `0x15`.

### Touch controller (CST816S) — init required

The touch chip is not usable as-is. Three registers must be written at boot or the
interface will feel broken:

| Reg | Name | Value | Why |
|---|---|---|---|
| `0xFE` | DisAutoSleep | `0x01` | Default 0 puts the chip into standby after **2 s** and it then swallows the first tap. Costs ~1.6 mA against the panel's own 41 mA |
| `0xFC` | LongPressTime | `0x02` | **Default is 10 s.** Unusable for a menu gesture |
| `0xEC` | MotionMask | `0x01` | Bit 0 = EnDClick, enables hardware double-click. Leave EnConUD/EnConLR off so slides report once |

I2C address `0x15`, fast mode (400 kHz), chip ID `0xB5` at register `0xA7`.

The controller has a **hardware gesture engine** — slide up/down/left/right, single
click, double click and long press are decoded on-chip and read from register `0x01`.
No gesture recognition happens in ESP32 firmware. See `docs/TOUCH.md`.

> `TP_IRQ` is deliberately left unconnected. Polling at 25 ms is ample and there is no
> spare GPIO. Wiring it in a v2 would allow wake-from-deep-sleep on touch.

### INMP441

| Module pin | ESP32-C3 pin |
|---|---|
| `VDD` | 3V3 |
| `GND` | GND |
| `SCK` | GPIO2 |
| `WS`  | GPIO8 |
| `SD`  | GPIO10 |
| `L/R` | **GND** — must be strapped, see below |

> **`L/R` is not optional.** It selects which half of the stereo frame the mic drives:
> GND = left, 3V3 = right. **Left floating, the INMP441 enables no output channel at all
> and tri-states `SD`** — so the data line reads as a bare pin and every sample is exactly
> zero. That is electrically indistinguishable from "no mic connected" or "mic
> unpowered", and it cost a full debug session on this build. **If the mic produces
> digital silence, check this pin first.**

> **INMP441 quirk:** it drives `SD` (data out) continuously, including during boot.
> GPIO10 is not a strapping pin, so this is safe — but do not move the mic to
> GPIO9, which is the BOOT strapping pin.

### 8002A amplifier

The 8002A takes an **analog** input. The ESP32-C3 has **no DAC**, so we generate the
analog signal with the C3's **sigma-delta modulator (SDM)** peripheral and filter it.

```
GPIO20 ──[ R1 1kΩ ]──┬──[ C1 10nF ]── GND
                     │
                     └──[ C2 100nF ]──┬── 8002A IN+
                                      │
                                  [ VR1 10kΩ pot ] ── GND     (volume)
```

- `R1` + `C1` form a 2-pole-ish low-pass at **fc ≈ 15.9 kHz** — kills the SDM carrier.
- `C2` is a **DC blocking** cap. Without it you inject DC into the amp and it will hum.

| 8002A pin | Connect to |
|---|---|
| `VCC` | 3V3, with **100 µF + 100 nF** to GND right at the module |
| `GND` | GND |
| `IN+` | via C2 from the RC filter |
| `IN-` | GND |
| `OUT+` / `OUT-` | speaker terminals |

> ⚠️ **The 8002A output is BTL (bridge-tied load). Neither speaker terminal is ground.**
> Do not ground either side of the speaker or tie it to the enclosure — you will
> short one half of the bridge and cook the amp.

### Speaker

8 Ω, 2 W, 28-40 mm round or rectangular. **Not in your parts list** — you have the
8002A amp module but need the driver itself. See `docs/BOM.md`.

### Battery + charging + power

```
18650 (+) ── TP4056 B+ ──[ protection: DW01 + FS8205 ]── OUT+ ──┬── POWER SWITCH
                                                                │
18650 (-) ── TP4056 B- ──────────────────────── OUT- ───────────┴── GND
                                                                       │
                                        ┌──────────────────────────────┘
                                        │
                              [ 3.3V REGULATOR ]  ← MUST be buck-boost or low-dropout
                                        │
                                        ├── 3V3 rail (1000 µF bulk + 100 nF)
                                        │
                                        ├── ESP32 `3V3` pin   ← bypass the onboard LDO
                                        └── VBAT divider ── GPIO21
```

| Net | Notes |
|---|---|
| `VBAT` | 18650 +, after protection, before regulator. 3.0-4.2 V |
| `3V3` | Regulator output. Feed the ESP32 **3V3 pin**, not 5V |

> ⚠️ **The battery divider must sit on an ADC pin — GPIO3, not GPIO21.**
>
> The ESP32-C3's ADC pins are:
>
> | ADC | Pins |
> |---|---|
> | ADC1 | **GPIO0 – GPIO4** (5 channels) |
> | ADC2 | GPIO5 (1 channel, and Espressif's errata flags it as unreliable) |
>
> An earlier revision put the divider on **GPIO21** and called it `ADC1_CH5`. That
> cannot work: GPIO21 has no ADC, and ADC1 has no channel 5 at all. Every ADC pin was
> already spent — GPIO0/1 on the touch I2C bus, GPIO2 on `I2S_BCLK`, GPIO3 on the talk
> button, GPIO4 on `LCD_CLK`.
>
> **The fix costs nothing: move the talk button to GPIO21.** A button is a plain digital
> input, so the missing ADC is irrelevant to it, and GPIO21 was sitting free. That
> releases **GPIO3 = ADC1_CH3** for the divider — where it should have been all along.
>
> | Net | Wiring |
> |---|---|
> | `VBAT_SENSE` | `VBAT` → 100 kΩ → **GPIO3** → 47 kΩ → GND. Ratio 47/(100+47) = 0.3197 |
> | `BTN_TALK` | **GPIO21** → button → GND. Internal pull-up, active low |
>
> **Battery sense math:** at 4.2 V the divider presents 1.343 V, comfortably inside the
> 0–2.5 V range at 11 dB attenuation. `VBAT = adc_mv / 1000.0 / 0.3197`.
>
> **Optional upgrade — a real fuel gauge.** A divider infers level from voltage, and
> Li-ion's discharge curve is flat through the middle, so the reading is crude. A
> **MAX17048** breakout (I2C address `0x36`, ~$3, a small module — not a HAT) does
> proper fuel gauging and reports percentage directly. It rides the existing touch I2C
> bus on GPIO0/1, needs no ADC pin, and would let the button stay on GPIO3. The
> **INA219/INA226** is the alternative if you also want current. Neither is required —
> the button swap alone fixes the design.

> **On the ACS712:** it is a *current* sensor, not a voltage one, and it fits badly here
> on three counts. It needs a **5.0 V** supply (this board runs 3.3 V, so it would need a
> boost converter); its output sits at VCC/2 = 2.5 V and swings to **3.4 V** on the ±5 A
> variant, exceeding the 3.3 V ADC range, so it would need a divider on top; and it still
> requires an ADC pin, of which there are none. If you want current as well as voltage,
> the INA219/INA226 gives you both over I2C at 3.3 V.

> ⚠️ **Do not power the board from USB-C and the 18650 regulator at the same time.**
> Two regulators fighting on the 3V3 net is a bad time. Either use the TP4056's
> load-sharing output, or just unplug USB before running on battery.
