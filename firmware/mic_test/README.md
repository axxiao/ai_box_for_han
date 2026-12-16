# mic_test — INMP441 bring-up test

A standalone PlatformIO project that reads the INMP441 over I2S and prints
per-channel levels. Kept separate from the main firmware so it builds in seconds
and cannot be confused with it.

## Pins (must match the real wiring)

| INMP441 | ESP32-C3 |
|---|---|
| SCK / BCLK | GPIO2 |
| WS / LRCL | GPIO8 |
| SD (data) | GPIO10 |
| L/R | GND for left, 3V3 for right — **do not leave floating** |
| VDD | 3V3 |
| GND | GND |

## Build, flash, read

```bash
PIO=/home/alex/projects/han-ai-box/.venv-pio/bin/pio
cd /home/alex/projects/han-ai-box/firmware/mic_test

sg dialout -c "$PIO run -t upload --upload-port /dev/ttyACM1"

# reading the console needs the reset driven by hand, because opening the port
# asserts DTR which resets the chip and loses the banner
sg dialout -c '/home/alex/projects/han-ai-box/.venv/bin/python \
    /home/alex/.hermes/cache/scratch/c3_boot_capture.py'
```

## What the output means

Each line reports both channels separately:

```
L rms=  0.0 pk= 0 | R rms=  0.0 pk= 0 | raw pk L= 0 R= 0 | OR=0x00000000
```

- **`OR=`** is the bitwise OR of every raw 32-bit word in the block. This exists
  to separate "the line is idle" from "my `>>8` shift threw the signal away".
  `OR=0x00000000` means every bit of every word is zero — the data line is
  genuinely doing nothing, and it is not a scaling bug.
- A working mic always shows a non-zero noise floor, even in a silent room.
  Exactly zero on both channels is not a quiet mic; it is no mic.

## The tri-state probe

At boot, before I2S is started, the firmware reads the SD pin twice — once with
the internal pull-up enabled, once with the pull-down:

| pull-up | pull-down | meaning |
|---|---|---|
| 1 | 0 | **floating** — the pin follows the pull, so nothing is driving it |
| 0 | 0 | something is holding it low |
| 1 | 1 | something is driving it high |

A floating SD pin means the mic's data output is not reaching the MCU. That
covers three cases, which look electrically identical and have to be separated
with a meter: the SD wire is absent or on the wrong pin, the mic is unpowered
(an unpowered INMP441 tri-states its output), or L/R is floating so the mic
never enables an output channel.

## Result observed on this board (2026-12-13)

```
Pin probe (pull-up, then pull-down; following both = floating):
  ctrl0 GPIO0    up=1 down=0  -> FLOATING - nothing driving it
  ctrl1 GPIO1    up=1 down=0  -> FLOATING - nothing driving it
  ctrl21 GPIO21   up=1 down=0  -> FLOATING - nothing driving it
  BCLK  GPIO2    up=0 down=0  -> DRIVEN LOW
  WS    GPIO8    up=1 down=1  -> DRIVEN HIGH
  BOOT  GPIO9    up=1 down=1  -> DRIVEN HIGH
  SD    GPIO10   up=1 down=0  -> FLOATING - nothing driving it

I2S init:
  i2s_driver_install     OK (0)
  i2s_set_pin            OK (0)
L rms=0.0 pk=0 | R rms=0.0 pk=0 | raw pk L=0 R=0 | OR=0x00000000
```

Reading this:

- **The controls matter.** GPIO0, GPIO1 and GPIO21 are unconnected in this
  build, and all three read FLOATING. That establishes "following both pulls"
  as what a bare pin looks like on this chip, so the other four rows are
  meaningful rather than an artifact of the probe method.
- **`BOOT` GPIO9 reading DRIVEN HIGH is expected and benign.** GPIO9 is the
  BOOT strapping pin and carries a documented internal pull-up. It is not a
  fault and should not be chased.
- **`SD` GPIO10 FLOATING is the fault.** Nothing is driving the data line, so
  every sample is zero. Confirmed twice, independently.
- **`BCLK` GPIO2 held LOW and `WS` GPIO8 held HIGH** are being held to opposite
  rails by something stronger than the ~45 k internal pull-up. Worth checking
  physically: if a power rail has landed on a signal pin, that is both a
  likely cause and a risk to the parts.

The ESP32-C3 side is proven good: the chip boots cleanly, I2S installs without
error, and the DMA delivers 256 frames per read. **The fault is on the
microphone side.**

Note also that the ROM boot nibble changed from `boot:0xc` to `boot:0xe` between
two runs of the *same* reset method, which means a strapping pin level moved —
independent evidence that the wiring was altered between the two tests.

## RESOLVED — the root cause was the `L/R` pin

Strapping `L/R` to GND fixed it immediately. Floating, the INMP441 enabled no
output channel and tri-stated `SD`, which is electrically identical to a missing
or unpowered mic — hence the false trail through the wiring.

After the fix, over 29 samples:

| | |
|---|---|
| Left rms | 7,630 to 1,104,130 (median 40,857) |
| Left peak | 17,090 to 1,415,870 |
| Right rms | **0 on every sample** — confirms left-channel selection |
| Level | 0.1 % to 13.2 % of 24-bit full scale |
| Spread | **145x** across samples → live audio, not a stuck line |

`SD` also moved from `FLOATING` to `DRIVEN LOW` in the pin probe, i.e. the mic is
now actively driving the data line.

**Lesson for the wiring table:** document the *consequence* of `L/R`, not just
the connection. A bare "L/R → GND" row is easy to skip and costs a session.
