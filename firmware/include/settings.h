/*
 * settings.h — user-facing preferences: volume, brightness, volume limit,
 * mute hours, language, session stats, and the software wall-clock.
 *
 * Everything here is persisted in NVS (namespace CFG_NVS_NAMESPACE, the same
 * one net.cpp uses) so it survives a power cycle.  The volume limit and mute
 * hours are the two that matter for a child: the limit stops him turning the
 * box to full, mute hours keep it quiet at bedtime.
 *
 * THE CLOCK.  The ESP32-C3 has no RTC and we deliberately do NOT call a public
 * NTP server (that would leak the household's IP and wake pattern).  Instead
 * the server sends {"type":"time","epoch":..,"tz_offset_min":..} on connect
 * and we run a software clock from millis().  If the server never speaks, the
 * clock stays invalid and mute hours FAIL OPEN — the box keeps working.
 */
#pragma once

#include "app.h"

namespace settings {

enum class Lang : uint8_t { English = 0, Chinese = 1 };

/* A snapshot of the persisted state (cheap to copy). */
struct State {
  uint8_t  volume;        /* 0..100, always <= volumeLimit               */
  uint8_t  volumeLimit;   /* 20..100                                      */
  uint8_t  brightness;    /* 10..100                                      */
  Lang     language;
  bool     muteEnabled;
  uint16_t muteStartMin;  /* minutes since local midnight                 */
  uint16_t muteEndMin;    /* exclusive end; may wrap past midnight        */
  uint32_t turnsToday;
  uint32_t turnsSinceReset;
};

/* Load from NVS and apply volume + brightness to the hardware. */
void begin();

const State &get();

/* --- volume ---------------------------------------------------------- */
void setVolume(uint8_t percent);          /* clamped to volumeLimit       */
void volumeStep(int deltaPercent);        /* slide: +/- CFG_VOL_STEP_PCT  */
void setVolumeLimit(uint8_t percent);     /* clamps current volume too    */
uint8_t volumePercent();                  /* convenience                  */

/* --- display --------------------------------------------------------- */
void setBrightness(uint8_t percent);      /* drives LEDC on CFG_PIN_LCD_BL*/

/* --- mute hours ------------------------------------------------------ */
void setMute(bool enabled, uint16_t startMin, uint16_t endMin);
/* True if the box should currently be silent.  FAILS OPEN: no clock or mute
 * disabled both return false. */
bool muted();

/* --- language -------------------------------------------------------- */
void setLanguage(Lang l);

/* --- stats ----------------------------------------------------------- */
void countTurn();                         /* one answered turn            */
void resetStats();                        /* clears stats and volume      */

/* Persist the whole State to NVS. */
void save();

/* --- software clock -------------------------------------------------- */
void     setTime(uint32_t epoch, int16_t tzOffsetMin);
bool     clockValid();
uint32_t nowEpoch();
int      nowMinuteOfDay();                /* -1 when the clock is invalid */

/* Parent-menu item labels, so the renderer and the action handler agree. */
const char *menuLabel(uint8_t index);
uint8_t     menuItemCount();

}  // namespace settings
