/*
 * sensors.h — CST816S capacitive touch panel and battery monitoring.
 *
 * The CST816S has a hardware gesture engine: we read one register and get
 * slide-up/down/left/right, single click, double click and long press for
 * free.  This module decodes that register, resolves where the finger landed
 * (hit-testing) and hands the main loop a small queue of touch events.
 *
 * It also keeps the "finger is down" bit used by the push-to-talk path, and
 * the timestamp of the finger-down edge, which the parent-menu corner hold
 * needs (the hardware long press fires at 2 s but the menu wants 3 s).
 */
#pragma once

#include "app.h"
#include "gesture.h"

namespace sensors {

/* Bring up the touch I2C bus and the battery ADC. */
void begin();

/* Sample both sensors as needed (non-blocking).  Call from the main loop. */
void poll(uint32_t nowMs);

/* True while a finger is on the panel (used as an extra push-to-talk input). */
bool touchHeld();

/* Last known finger coordinates (0 when no finger). */
uint16_t touchX();
uint16_t touchY();

/* millis() at the moment the current finger-down began (0 if not held). */
uint32_t touchDownMs();

/* A decoded touch gesture plus where it landed. */
struct TouchEvent {
  gesture::Gesture gesture;
  gesture::Region  region;
  uint16_t         x;
  uint16_t         y;
};

/* Pop one queued event.  Returns false when the queue is empty.  Call this
 * in a loop each frame — reading GestureID clears it in hardware, so a missed
 * pop means a lost gesture. */
bool popEvent(TouchEvent &out);

/* Pure hit-test: which Region does a screen point fall in?  Exposed so the
 * host test can exercise it without an I2C bus. */
gesture::Region hitTest(uint16_t x, uint16_t y);

}  // namespace sensors
