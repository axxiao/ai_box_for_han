# display_test — ST7789V2 + CST816S bring-up

Proves the panel, the SPI wiring, RGB order and the touch controller, then
freezes on the first touch.

## Pins

| Signal | GPIO |
|---|---|
| `LCD_CLK` (SPI SCK) | 4 |
| `LCD_DC` | 5 |
| `LCD_DIN` (SPI MOSI) | 6 |
| `LCD_CS` | 7 |
| `LCD_BL` (backlight) | 9 |
| `TP_SDA` (I2C) | 0 |
| `TP_SCL` (I2C) | 1 |

`LCD_RST` and `TP_RST` are tied to the ESP32 `EN` pin, so there is no reset GPIO
to drive — pass `-1` for the display's reset.

## Sequence

1. **Colour bars** for 900 ms — proves the panel, the SPI link and the RGB order.
   If red and blue are swapped, that is a colour-order fault, not wiring.
2. **Idle screen** — rabbit face, "Tuobi", "Touch the screen".
3. **First touch** → freezes on a green result screen showing x, y and the
   decoded gesture, and stops polling. Reflash or reset to run again.

## Result on real hardware (2026-12-13)

```
 I2C scan: 0x15
 CST816S chip ID @0xA7: read 0xB5 (expected 0xB5 - OK)
 TOUCH  fingers=1  x=108 y=128  gesture=0x00 (-)
```

- **I2C scan found exactly one device, `0x15`** — the CST816S, at the address the
  datasheet gives. Nothing else on the bus, no stragglers.
- **Chip ID read back `0xB5`**, matching the datasheet. The touch controller is
  genuinely present and responding, not merely ACKing.
- **Touch coordinates landed in range** (108, 128 on a 240x280 panel), so the
  panel's coordinate space matches the display's.

`gesture=0x00` is expected, not a fault: the screen freezes on touch-*down*,
before any gesture completes. A gesture code only appears on release.

## Known cosmetic warning

```
[E][esp32-hal-spi.c:227] spiAttachMISO(): SPI Does not have default pins on ESP32C3!
```

Harmless. It is logged at error level but means only that MISO was passed as
`-1`. The display is write-only and needs no MISO, and every pin is already
allocated — there is no spare to give it.

## I2C speed

Runs at **100 kHz**, not the 400 kHz the final firmware will use. At 100 kHz
almost any pull-up value works, which deliberately takes the 4.7 kΩ vs 10 kΩ
question out of the picture while bringing the panel up. Switch to 400 kHz once
the 4.7 kΩ pull-ups are confirmed fitted.

## Reflashing

```bash
PIO=/home/alex/projects/han-ai-box/.venv-pio/bin/pio
sg dialout -c "$PIO run -t upload --upload-port /dev/ttyACM1"
```

Libraries are pulled automatically: Adafruit ST7789 1.12.0, Adafruit GFX
1.13.0, Adafruit BusIO 1.17.4.
