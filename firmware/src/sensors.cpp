/*
 * sensors.cpp — CST816S capacitive touch + 18650 battery monitor.
 *
 * TOUCH
 *   The panel's touch controller is a CST816S on I2C address 0x15 (write
 *   address 0x2A, read address 0x2B).  Its IRQ line is *not* wired to the
 *   ESP32, so we poll every CFG_TOUCH_POLL_MS.  Register map (Waveshare /
 *   Hynitron):
 *     0x01 GestureID   0x02 FingerNum
 *     0x03 XposH       0x04 XposL     0x05 YposH   0x06 YposL
 *     0xA7 ChipID (0xB5 for CST816S)
 *     0xFE DisAutoSleep   0xFC LongPressTime   0xEC MotionMask
 *
 *   The gesture engine is IN HARDWARE.  We never detect swipes in firmware —
 *   we read one byte and translate it.  Reading GestureID clears it, so the
 *   moment a non-zero gesture appears we decode + enqueue it.
 *
 *   Three init writes are mandatory or the chip is unusable:
 *     0xFE = 0x01   DisAutoSleep — the default (0) puts the chip in standby
 *                   after 2 s and it then eats the first tap.
 *     0xFC = 2      LongPressTime — the default (0x0A) is 10 s, useless.
 *     0xEC = 0x01   MotionMask bit0 = EnDClick (enable double click).  We
 *                   leave EnConUD/EnConLR (bits 1-2) OFF so a slide reports
 *                   once instead of streaming repeats.
 *
 * BATTERY
 *   VBAT -> 100k -> GPIO3 -> 47k -> GND, divider ratio 47/(100+47) = 0.3197.
 *   GPIO3 is ADC1_CH3.  An earlier revision used GPIO21, which has NO ADC on
 *   the ESP32-C3 (ADC1 is GPIO0-4 only); the talk button moved to GPIO21 to
 *   free GPIO3.  We use the calibrated analogReadMilliVolts() and divide by
 *   the ratio.
 */
#include "sensors.h"

#include <Wire.h>

#include "config.h"

namespace sensors {

static const uint8_t CST816S_ADDR = 0x15;

/* Register addresses (from the Waveshare register declaration). */
static const uint8_t REG_GESTURE   = 0x01;   /* + FingerNum, X, Y follow   */
static const uint8_t REG_MOTION    = 0xEC;   /* MotionMask                 */
static const uint8_t REG_LONGPRESS = 0xFC;   /* LongPressTime              */
static const uint8_t REG_AUTOSLEEP = 0xFE;   /* DisAutoSleep               */
static const uint8_t REG_CHIPID    = 0xA7;   /* 0xB5                       */

/* The Arduino adc_attenuation_t enum is ADC_0db / ADC_2_5db / ADC_6db /
 * ADC_11db on BOTH core 2.x and 3.x.  ADC_ATTEN_DB_12 is an ESP-IDF enum name
 * that was never part of the Arduino API, so it does not compile.  (IDF 5.x
 * renames the 11 dB setting to 12 dB internally, but the Arduino name is
 * unchanged, so no version gate is needed.) */
#define CFG_ADC_ATTEN ADC_11db

/* ------------------------------------------------------------------ *
 *  Touch state                                                        *
 * ------------------------------------------------------------------ */
static bool     s_touchHeld   = false;
static uint16_t s_touchX      = 0;
static uint16_t s_touchY      = 0;
static uint32_t s_downMs      = 0;      /* millis() of the finger-down edge */
static uint32_t s_lastTouchMs = 0;

/* Small FIFO of decoded events.  Both producer (poll) and consumer
 * (popEvent) run on the loop task, so no locking is required. */
static const uint8_t EVQ_LEN = 4;
static TouchEvent    s_evq[EVQ_LEN];
static uint8_t       s_evHead = 0, s_evTail = 0;

static uint32_t s_lastBattMs  = 0;
static uint32_t s_vbatFiltMv  = 0;

/* ------------------------------------------------------------------ *
 *  I2C helpers                                                        *
 * ------------------------------------------------------------------ */
static bool cstRead(uint8_t reg, uint8_t *buf, uint8_t len) {
  Wire.beginTransmission(CST816S_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)CST816S_ADDR, (uint8_t)len) != len)
    return false;
  for (uint8_t i = 0; i < len; i++) buf[i] = (uint8_t)Wire.read();
  return true;
}

static void cstWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(CST816S_ADDR);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

/* ------------------------------------------------------------------ *
 *  Hit-testing — pure, so the host test can call it directly.         *
 *                                                                     *
 *  The corner rectangle is tested FIRST: it sits on top of the volume *
 *  button (the bottom-right of the strip), so a click there is a      *
 *  volume click and a 3 s hold there is the parent menu.              *
 * ------------------------------------------------------------------ */
static inline int dist2(int ax, int ay, int bx, int by) {
  const int dx = ax - bx, dy = ay - by;
  return dx * dx + dy * dy;
}

gesture::Region hitTest(uint16_t x, uint16_t y) {
  using gesture::Region;

  /* Bottom-right 60x60 corner -> parent-menu zone (also the volume button). */
  if (x >= CFG_MENU_ZONE_X && x < CFG_MENU_ZONE_X + CFG_MENU_ZONE_W &&
      y >= CFG_MENU_ZONE_Y && y < CFG_MENU_ZONE_Y + CFG_MENU_ZONE_H) {
    return Region::MenuZone;
  }

  /* Control strip: three 80px targets centred at 44 / 120 / 196.  Split at
   * the midpoints (82 and 158) so the widest target always wins. */
  if (y >= CFG_STRIP_Y) {
    if (x < (CFG_STRIP_CX0 + CFG_STRIP_CX1) / 2) return Region::StripPrev;
    if (x < (CFG_STRIP_CX1 + CFG_STRIP_CX2) / 2) return Region::StripTalk;
    return Region::StripVolume;
  }

  /* Face region: ears and mouth are little circular hit targets; anything
   * else on the face is Face. */
  if (dist2(x, y, CFG_EAR_LX, CFG_EAR_Y) <= CFG_EAR_R * CFG_EAR_R)
    return Region::EarL;
  if (dist2(x, y, CFG_EAR_RX, CFG_EAR_Y) <= CFG_EAR_R * CFG_EAR_R)
    return Region::EarR;
  if (dist2(x, y, CFG_MOUTH_CX, CFG_MOUTH_CY) <= CFG_MOUTH_HIT_R * CFG_MOUTH_HIT_R)
    return Region::Mouth;
  return Region::Face;
}

static void pushEvent(const TouchEvent &ev) {
  const uint8_t next = (uint8_t)((s_evHead + 1) % EVQ_LEN);
  if (next == s_evTail) return;      /* full: drop the oldest-ish, keep new */
  s_evq[s_evHead] = ev;
  s_evHead = next;
}

bool popEvent(TouchEvent &out) {
  if (s_evHead == s_evTail) return false;
  out = s_evq[s_evTail];
  s_evTail = (uint8_t)((s_evTail + 1) % EVQ_LEN);
  return true;
}

/* Map the raw GestureID byte to our enum; unknown codes become None. */
static gesture::Gesture decodeGesture(uint8_t raw) {
  using gesture::Gesture;
  switch (raw) {
    case 0x01: return Gesture::SlideUp;
    case 0x02: return Gesture::SlideDown;
    case 0x03: return Gesture::SlideLeft;
    case 0x04: return Gesture::SlideRight;
    case 0x05: return Gesture::SingleClick;
    case 0x0B: return Gesture::DoubleClick;
    case 0x0C: return Gesture::LongPress;
    default:   return Gesture::None;   /* 0x00 none, and anything unknown */
  }
}

static void touchPoll(uint32_t nowMs) {
  if ((uint32_t)(nowMs - s_lastTouchMs) < CFG_TOUCH_POLL_MS) return;
  s_lastTouchMs = nowMs;

  uint8_t d[6];
  if (!cstRead(REG_GESTURE, d, sizeof(d))) {
    /* The controller NACKs while it is asleep or the bus is idle; treat as
     * "not touched" rather than latching a stale state. */
    s_touchHeld = false;
    s_downMs    = 0;
    return;
  }

  const uint8_t raw     = d[0];
  const uint8_t fingers = d[1];
  const uint16_t x = (uint16_t)(((d[2] & 0x0F) << 8) | d[3]);   /* 12-bit */
  const uint16_t y = (uint16_t)(((d[4] & 0x0F) << 8) | d[5]);   /* 12-bit */

  const bool held = (fingers > 0);

  if (held) {
    s_touchX = x;
    s_touchY = y;
    if (!s_touchHeld) s_downMs = nowMs;   /* finger-down edge timestamp */
  } else if (s_touchHeld) {
    s_downMs = 0;                          /* released */
  }
  s_touchHeld = held;

  /* GestureID is cleared by the read above, so consume it now. */
  const gesture::Gesture g = decodeGesture(raw);
  if (g != gesture::Gesture::None) {
    TouchEvent ev;
    ev.gesture = g;
    ev.x = x;
    ev.y = y;
    ev.region = hitTest(x, y);
    pushEvent(ev);
  }
}

/* ------------------------------------------------------------------ *
 *  Battery                                                            *
 * ------------------------------------------------------------------ */
static void batteryPoll(uint32_t nowMs) {
  if ((uint32_t)(nowMs - s_lastBattMs) < CFG_BATT_PERIOD_MS) return;
  s_lastBattMs = nowMs;

  /* Average a few conversions — the ESP32-C3 ADC is noisy at the top of its
   * range and this value drives the on-screen battery icon. */
  uint32_t acc = 0;
  for (int i = 0; i < 8; i++) acc += analogReadMilliVolts(CFG_PIN_VBAT_SENSE);
  const uint32_t pinMv = acc / 8;

  const uint32_t vbatMv = (uint32_t)((float)pinMv / 0.3197f + 0.5f);
  s_vbatFiltMv = s_vbatFiltMv ? (s_vbatFiltMv * 3 + vbatMv) / 4 : vbatMv;
  g_vbatMv = s_vbatFiltMv;

  if (s_vbatFiltMv < CFG_BATT_LOW_MV) {
    Serial.printf("[pwr] LOW BATTERY: %lu mV\n", (unsigned long)s_vbatFiltMv);
  }
}

/* ------------------------------------------------------------------ *
 *  Public API                                                         *
 * ------------------------------------------------------------------ */
void begin() {
  Wire.begin(CFG_PIN_TP_SDA, CFG_PIN_TP_SCL, 400000);   /* fast mode */
  delay(50);

  /* Mandatory init writes — without these the chip is unusable. */
  cstWrite(REG_AUTOSLEEP, 0x01);              /* DisAutoSleep             */
  cstWrite(REG_LONGPRESS, CFG_CST_LONGPRESS_S);/* 2 s long press          */
  cstWrite(REG_MOTION,    0x01);              /* EnDClick only           */

  uint8_t id = 0;
  if (cstRead(REG_CHIPID, &id, 1)) {
    Serial.printf("[touch] CST816S chip id = 0x%02X (expect 0xB5)\n", id);
    if (id != 0xB5)
      Serial.println("[touch] WARNING: unexpected chip id — check wiring");
  } else {
    Serial.println("[touch] CST816S not answering (check SDA/SCL/pull-ups)");
  }

  analogSetAttenuation(CFG_ADC_ATTEN);   /* ~0..3.1 V input range */
  (void)analogReadMilliVolts(CFG_PIN_VBAT_SENSE);  /* prime the ADC */
}

void poll(uint32_t nowMs) {
  touchPoll(nowMs);
  batteryPoll(nowMs);
}

bool     touchHeld()  { return s_touchHeld; }
uint16_t touchX()     { return s_touchX; }
uint16_t touchY()     { return s_touchY; }
uint32_t touchDownMs() { return s_downMs; }

}  // namespace sensors
