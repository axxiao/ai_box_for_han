/*
 * settings.cpp — persisted preferences + the software clock.
 *
 * See settings.h for the design notes (NVS, no-NTP clock, fail-open mute).
 * Volume and brightness are applied straight to the audio and display modules
 * here, so the rest of the firmware only ever talks to `settings::`.
 */
#include "settings.h"

#include <Preferences.h>

#include "audio.h"
#include "config.h"
#include "display.h"

namespace settings {

/* NVS keys (shared namespace with net.cpp — keep them short and distinct). */
static const char *K_VOL     = "vol";
static const char *K_VOLLIM  = "vollim";
static const char *K_BRIGHT  = "bright";
static const char *K_LANG    = "lang";
static const char *K_MUTE_EN = "muteEn";
static const char *K_MUTE_S  = "muteS";
static const char *K_MUTE_E  = "muteE";
static const char *K_TURNS   = "turns";
static const char *K_TRESET  = "treset";

static Preferences s_prefs;

static State s_state = {
    /*volume*/       CFG_VOL_LIMIT_DEF,
    /*volumeLimit*/  CFG_VOL_LIMIT_DEF,
    /*brightness*/   CFG_BRIGHT_DEF,
    /*language*/     Lang::English,
    /*muteEnabled*/  false,
    /*muteStartMin*/ 21 * 60,   /* 21:00 default window if enabled */
    /*muteEndMin*/   7 * 60,    /* 07:00 */
    /*turnsToday*/   0,
    /*turnsSinceReset*/ 0,
};

/* --- software clock -------------------------------------------------- */
static bool     s_clockValid = false;
static uint32_t s_epochAtSync = 0;   /* epoch when setTime() was called     */
static uint32_t s_millisAtSync = 0;  /* millis() at that instant            */
static int16_t  s_tzOffsetMin = 660; /* +11:00 Australia/Melbourne (AEDT)   */

/* ------------------------------------------------------------------ *
 *  Helpers                                                            *
 * ------------------------------------------------------------------ */
static uint8_t clamp8(int v, int lo, int hi) {
  if (v < lo) v = lo;
  if (v > hi) v = hi;
  return (uint8_t)v;
}

static void applyVolume() {
  /* The stored volume is always <= the limit, but clamp defensively. */
  uint8_t v = s_state.volume;
  if (v > s_state.volumeLimit) v = s_state.volumeLimit;
  audio::setVolume(v);
}

static void applyBrightness() {
  disp::setBacklight(s_state.brightness);
}

/* ------------------------------------------------------------------ *
 *  Public API                                                         *
 * ------------------------------------------------------------------ */
void begin() {
  s_prefs.begin(CFG_NVS_NAMESPACE, false);

  s_state.volumeLimit   = clamp8(s_prefs.getUShort(K_VOLLIM,  CFG_VOL_LIMIT_DEF),
                                 CFG_VOL_LIMIT_MIN, CFG_VOL_LIMIT_MAX);
  s_state.volume        = clamp8(s_prefs.getUShort(K_VOL,      s_state.volumeLimit),
                                 0, s_state.volumeLimit);
  s_state.brightness    = clamp8(s_prefs.getUShort(K_BRIGHT,   CFG_BRIGHT_DEF),
                                 CFG_BRIGHT_MIN, CFG_BRIGHT_MAX);
  s_state.language      = (Lang)clamp8(s_prefs.getUShort(K_LANG, 0), 0, 1);
  s_state.muteEnabled   = s_prefs.getBool(K_MUTE_EN, false);
  s_state.muteStartMin  = s_prefs.getUShort(K_MUTE_S, 21 * 60);
  s_state.muteEndMin    = s_prefs.getUShort(K_MUTE_E, 7 * 60);
  s_state.turnsToday    = s_prefs.getULong(K_TURNS, 0);
  s_state.turnsSinceReset = s_prefs.getULong(K_TRESET, 0);
  s_prefs.end();

  applyVolume();
  applyBrightness();

  Serial.printf("[set] vol=%u/%u bright=%u lang=%u mute=%d\n",
                s_state.volume, s_state.volumeLimit, s_state.brightness,
                (unsigned)s_state.language, s_state.muteEnabled ? 1 : 0);
}

const State &get() { return s_state; }

void setVolume(uint8_t percent) {
  if (percent > s_state.volumeLimit) percent = s_state.volumeLimit;
  s_state.volume = percent;
  applyVolume();
  save();
}

void volumeStep(int deltaPercent) {
  int v = (int)s_state.volume + deltaPercent;
  if (v < 0) v = 0;
  if (v > s_state.volumeLimit) v = s_state.volumeLimit;
  s_state.volume = (uint8_t)v;
  applyVolume();
  save();
}

uint8_t volumePercent() { return s_state.volume; }

void setVolumeLimit(uint8_t percent) {
  s_state.volumeLimit = clamp8(percent, CFG_VOL_LIMIT_MIN, CFG_VOL_LIMIT_MAX);
  if (s_state.volume > s_state.volumeLimit)
    s_state.volume = s_state.volumeLimit;
  applyVolume();
  save();
}

void setBrightness(uint8_t percent) {
  s_state.brightness = clamp8(percent, CFG_BRIGHT_MIN, CFG_BRIGHT_MAX);
  applyBrightness();
  save();
}

void setMute(bool enabled, uint16_t startMin, uint16_t endMin) {
  s_state.muteEnabled  = enabled;
  s_state.muteStartMin = startMin % 1440;
  s_state.muteEndMin   = endMin % 1440;
  save();
}

bool muted() {
  if (!s_state.muteEnabled) return false;   /* fail open: mute off          */
  if (!s_clockValid)        return false;   /* fail open: no wall clock yet */
  const int now = nowMinuteOfDay();
  if (now < 0) return false;

  const int s = s_state.muteStartMin;
  const int e = s_state.muteEndMin;
  if (s == e) return false;                 /* zero-length window = never   */
  if (s < e)  return (now >= s && now < e);
  /* Window wraps past midnight (e.g. 21:00 -> 07:00). */
  return (now >= s || now < e);
}

void setLanguage(Lang l) { s_state.language = l; save(); }

void countTurn() {
  s_state.turnsToday++;
  s_state.turnsSinceReset++;
  save();
}

void resetStats() {
  s_state.turnsToday = 0;
  s_state.turnsSinceReset = 0;
  /* "Reset clears stats and volume" — drop volume back to the limit's
   * default-ish middle rather than all the way to zero. */
  s_state.volume = CFG_VOL_LIMIT_DEF;
  if (s_state.volume > s_state.volumeLimit) s_state.volume = s_state.volumeLimit;
  applyVolume();
  save();
}

void save() {
  s_prefs.begin(CFG_NVS_NAMESPACE, false);
  s_prefs.putUShort(K_VOL,     s_state.volume);
  s_prefs.putUShort(K_VOLLIM,  s_state.volumeLimit);
  s_prefs.putUShort(K_BRIGHT,  s_state.brightness);
  s_prefs.putUShort(K_LANG,    (uint16_t)s_state.language);
  s_prefs.putBool  (K_MUTE_EN, s_state.muteEnabled);
  s_prefs.putUShort(K_MUTE_S,  s_state.muteStartMin);
  s_prefs.putUShort(K_MUTE_E,  s_state.muteEndMin);
  s_prefs.putULong (K_TURNS,   s_state.turnsToday);
  s_prefs.putULong (K_TRESET,  s_state.turnsSinceReset);
  s_prefs.end();
}

/* ------------------------------------------------------------------ *
 *  Software clock                                                     *
 * ------------------------------------------------------------------ */
void setTime(uint32_t epoch, int16_t tzOffsetMin) {
  s_epochAtSync  = epoch;
  s_tzOffsetMin  = tzOffsetMin;
  s_millisAtSync = millis();
  s_clockValid   = true;
  Serial.printf("[set] clock set: epoch=%lu tz=%d min\n",
                (unsigned long)epoch, (int)tzOffsetMin);
}

bool clockValid() { return s_clockValid; }

uint32_t nowEpoch() {
  if (!s_clockValid) return 0;
  return s_epochAtSync + (millis() - s_millisAtSync) / 1000UL;
}

int nowMinuteOfDay() {
  if (!s_clockValid) return -1;
  /* Local seconds since epoch, then minute-of-day.  int64 keeps us safe from
   * overflow even far past 2038 (epoch is unsigned 32-bit here). */
  const int64_t localSec =
      (int64_t)nowEpoch() + (int64_t)s_tzOffsetMin * 60;
  int64_t mod = localSec % 86400;
  if (mod < 0) mod += 86400;
  return (int)(mod / 60);
}

/* ------------------------------------------------------------------ *
 *  Parent menu                                                        *
 * ------------------------------------------------------------------ */
static const char *const kMenuLabels[CFG_MENU_ITEMS] = {
    "Volume limit", "Brightness", "Mute hours", "Language",
    "WiFi setup",   "Session stats", "Reset", "Exit",
};

const char *menuLabel(uint8_t index) {
  if (index >= CFG_MENU_ITEMS) return "";
  return kMenuLabels[index];
}

uint8_t menuItemCount() { return CFG_MENU_ITEMS; }

}  // namespace settings
