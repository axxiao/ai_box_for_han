# The physical board

Verified against the real hardware, not assumed.

## Identification

| | |
|---|---|
| Board | ESP32-C3 Super Mini (QFN32) |
| Chip revision | **v0.4** |
| Flash | **4 MB** embedded, XMC (JEDEC mfr `0x20`, device `0x4016`) |
| Crystal | 40 MHz |
| USB | USB-Serial/JTAG, full-speed (12 Mb/s) |
| USB serial / MAC | `ac:27:6e:27:44:70` |
| Host port | `/dev/ttyACM1` (VID:PID `303a:1001`, bcdDevice `1.01`) |

The USB serial number *is* the chip's MAC address.

## State as found (2026-12-13)

**The board was completely unflashed** — no valid image in flash at all.

```
rst:0x7 (TG0WDT_SYS_RST),boot:0xc (SPI_FAST_FLASH_BOOT)
Build:Feb  7 2021
ESP-ROM:esp32c3-api1-20210207
invalid header: 0xffffffff      <- x3945 in 12 s
```

- `0xffffffff` is erased flash. The ROM bootloader cannot find a second-stage
  bootloader, retries, and gets watchdog-reset. That produced a **continuous reset
  loop with a ~2.7 s period**, which on USB shows up as the device
  re-enumerating every few seconds.
- **`boot:0xc (SPI_FAST_FLASH_BOOT)` is the important line.** That is the correct,
  normal boot mode, so the strapping pins (GPIO2/GPIO8/GPIO9) are being sampled
  correctly. The reset loop was **not** a wiring or strapping problem.
- Only the INMP441 was connected. It was not implicated.

Diagnosis: **hardware healthy, firmware absent.** Not a fault.

## Reproducing the check

```bash
# watch it loop
timeout 25 journalctl -k -f | grep 'usb 1-7'

# identify the chip (works even while it is looping)
esptool --chip esp32c3 --port /dev/ttyACM1 --before default-reset \
        --after no-reset flash-id
```

`esptool` gets through because it forces the chip into download mode, which stops
the loop for the duration.

## Host access

`/dev/ttyACM1` is `root:dialout 660`. `alex` was added to `dialout`, but the device
node is **recreated on every re-enumeration**, so a one-off `chmod` is undone within
seconds by the reset loop. To use the port from a shell whose session predates the
group change:

```bash
sg dialout -c 'esptool --chip esp32c3 --port /dev/ttyACM1 flash-id'
```

A proper fix is a udev rule in `/etc/udev/rules.d/`, which needs root.
