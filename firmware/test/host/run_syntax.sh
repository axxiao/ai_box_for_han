#!/usr/bin/env bash
#
# run_syntax.sh — host syntax check for the ESP32 firmware.
#
# There is no ESP32 toolchain in this environment, so instead of building we
# compile each translation unit to the point of syntax/semantic analysis with
# the HOST g++, against hand-written stub headers in ./stubs that mirror the
# real library APIs (TFT_eSPI, WebSockets, ArduinoJson, Wire, Preferences,
# WiFi, WebServer/DNSServer, the ESP-IDF drivers, FreeRTOS).
#
# This catches type errors, bad signatures, typos and missing includes — it
# does NOT prove the code links or runs on hardware.
set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
FW="$HERE/../.."
INC="$FW/include"
STUBS="$HERE/stubs"
CXX="${CXX:-g++}"
FLAGS="-std=gnu++20 -Wall -Wextra -fsyntax-only -I$STUBS -I$INC"

rc=0
for src in "$FW"/src/*.cpp; do
  echo "== g++ -fsyntax-only $(basename "$src") =="
  # shellcheck disable=SC2086
  if $CXX $FLAGS "$src"; then
    echo "   ok"
  else
    echo "   FAILED"
    rc=1
  fi
done
exit $rc
