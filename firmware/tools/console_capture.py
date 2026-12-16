#!/usr/bin/env python3
"""Capture the ESP32-C3 console from the first byte after a reset.

Opening a CDC port asserts DTR, which resets the chip on the ESP32-C3's
USB-Serial/JTAG -- so a reader that just opens and reads always misses the boot
banner. Here we hold the port, drive the reset ourselves via RTS, and read from
t=0.

    sg dialout -c '.venv/bin/python firmware/tools/console_capture.py'
    sg dialout -c '.venv/bin/python firmware/tools/console_capture.py 15'

The optional argument is the capture window in seconds (default 8). The port
must be writable by the caller -- `alex` is in `dialout`, but a shell session
that predates the group change needs `sg dialout -c ...`.
"""
import sys
import time

import serial

PORT = "/dev/ttyACM1"
SECONDS = float(sys.argv[1]) if len(sys.argv) > 1 else 8.0

s = serial.Serial(PORT, 115200, timeout=0.2)
s.dtr = False
s.rts = False
time.sleep(0.3)

# pulse EN (RTS) low then high -> clean reset into normal boot
s.rts = True
time.sleep(0.12)
s.rts = False

buf = b""
t0 = time.time()
while time.time() - t0 < SECONDS:
    try:
        d = s.read(4096)
    except Exception:                                     # noqa: BLE001
        break
    if d:
        buf += d
try:
    s.close()
except Exception:                                         # noqa: BLE001
    pass

print(buf.decode("utf-8", "replace"), end="")
print(f"\n--- {len(buf)} bytes ---", file=sys.stderr)