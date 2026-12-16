# Power — Han's AI Box

## VERIFIED ON HARDWARE — the onboard LDO is enough

Alex wired a single 18650 **straight to the Super Mini's 5V pin** and the box runs.
That supersedes the "external 3.3 V rail mandatory" conclusion below, and the reason
is worth recording because two different arguments are easy to conflate:

- **Dropout.** The AMS1117 warning below is about an *external AMS1117 module*
  (~1.2 V dropout). The Super Mini's own LDO is a low-dropout part
  (ME6211-class, ~100–250 mV), so a cell at 4.2 → 3.4 V stays in regulation for
  almost the entire discharge curve. The dropout argument was never about the
  onboard regulator — powering 5V from the cell is fine.
- **Current.** This is the real remaining risk and it is unchanged. The onboard
  LDO is rated ~500 mA, and a WiFi TX burst plus a speaker transient plus the
  backlight can approach that. It will not appear in an idle bench test.

So power it from the cell as built, but keep the **1000 µF bulk cap on 3V3**, and
treat a reset or a display glitch during a loud answer at low charge as the first
symptom of a current problem rather than a mysterious bug.

**Still mandatory — safety, not performance:** a TP4056 (or equivalent) with a
protection circuit between the cell and the board. Do not charge through the
ESP32, and do not run a bare unprotected 18650. Over-discharge and a short are
the two failure modes here that are dangerous rather than merely annoying.

> Battery sense: the divider must tap the **cell side**, so the firmware reads
> 3.4–4.2 V. A reading near 4.8–5.0 V means the sense wire is on the USB rail
> instead, which is what this box reported before the battery was fitted. The
> gauge deliberately refuses to draw a value outside 2.5–4.6 V for that reason.

## The regulator problem (read this first)

You listed "3.3 V regulate converter" without a part number. **Which one you have
decides whether this design works at all.**

### Why an AMS1117 will not work

The AMS1117-3.3 is the most common "3.3 V converter" module, and it is the wrong
part for a single 18650:

| | Value |
|---|---|
| AMS1117 dropout voltage | ~1.1-1.3 V at 1 A |
| Required input for 3.3 V out | **≥ 4.4-4.6 V** |
| 18650 output range | **3.0-4.2 V** |

A single 18650 **never** reaches 4.4 V. The regulator would be out of regulation
for the entire discharge curve — output sags with the battery, and the ESP32
browns out long before the cell is empty.

### What to use instead

Pick one:

| Option | Part | Notes |
|---|---|---|
| **Best** | Buck-boost module, 3.3 V @ ≥ 1.5 A | Holds 3.3 V from 3.0-4.2 V. TPS63060-based modules are common |
| **Good** | Low-dropout LDO: AP2112K-3.3 (250 mV @ 600 mA) | Simple, quiet. But 600 mA is *marginal* — see budget below |
| **Avoid** | AMS1117-3.3, LM1117, 662K | Dropout too high for one cell |

> If you already have a buck (not buck-boost) module like an MP1584EN: it works
> down to ~3.5 V input, then the rail sags. Usable, but you lose the bottom
> ~20 % of the battery and get glitchy audio near cutoff.

---

## Power budget

| Load | Idle | Average | Peak |
|---|---|---|---|
| ESP32-C3, WiFi associated | 20 mA | 100 mA | **350 mA** (TX burst) |
| Display + backlight | 25 mA | 42 mA | 60 mA (full brightness) |
| CST816S touch | 10 µA | 1 mA | 2 mA |
| INMP441 mic | 1.0 mA | 1.4 mA | 1.4 mA |
| 8002A @ moderate volume | 8 mA | 150 mA | **800 mA** (transient) |
| **Total** | **~54 mA** | **~295 mA** | **~1.21 A** |

**Design the regulator for ≥ 1.5 A**, not for the average. WiFi TX bursts and
speaker transients overlap.

### Runtime on a 18650

| Cell | Light use (~90 mA) | Typical (~295 mA) | Loud + streaming (~600 mA) |
|---|---|---|---|
| 2600 mAh | ~26 h | ~8.0 h | ~4.0 h |
| 3500 mAh | ~35 h | ~10.7 h | ~5.4 h |

Realistically Han will get **a day of on-and-off use per charge**.

---

## Mandatory protection parts

**A bare 18650 in a child's device is not acceptable.** You need all of these:

| Part | Why | Where |
|---|---|---|
| **TP4056 module (USB-C, with DW01 + FS8205)** | Charge + over-charge + over-discharge + over-current | Between cell and everything |
| **Power switch** | Physical off. No "it's asleep but still draining" | VBAT after protection |
| **1000 µF electrolytic + 100 nF ceramic** | Absorb WiFi TX and speaker transients | Across the 3V3 rail |
| **100 µF + 100 nF** | Local decoupling | At the 8002A VCC pins |

> Buy the TP4056 board that *explicitly* lists DW01/FS8205 protection. The cheap
> "TP4056 only" boards charge but do **not** protect against over-discharge — they
> will happily run a Li-ion cell down to 2.5 V and kill it.

### Charge current

Set the TP4056 `RPROG` resistor for **~500 mA**, not the default 1 A. A 1 A charge
into an 18650 in a sealed 3D-printed box gets warm. 500 mA is ~4 h for a 2600 mAh
cell and much kinder.

---

## Thermal notes

The enclosure has vent slots on both sides. Keep them clear:
- The 3.3 V regulator is the main heat source at high load.
- The 8002A gets warm at high volume — it is class AB, not class D.
- **Do not seal the battery in a closed bay with no airflow.** The design has a
  vented bay door for this reason.

## If you want better audio later

The 8002A is class AB and wastes power. If Han ends up using this heavily, swap to a
**MAX98357A** — it is an I2S class-D amp with a built-in DAC. That removes the SDM +
RC filter entirely, drops idle draw to ~2 mA, and sounds noticeably better. It costs
one GPIO (I2S DOUT) and we'd have to free one up.
