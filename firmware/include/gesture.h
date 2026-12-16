/*
 * gesture.h — the interaction model, isolated from every hardware header.
 *
 * This file deliberately includes nothing but <stdint.h>: the gesture ->
 * action decision is pure logic, so it can be compiled and unit-tested on the
 * host (see test/host/gesture_test.cpp) without an ESP32 toolchain.  The
 * firmware modules include it too, so the tested function IS the shipped one.
 *
 * The mapping is the table in docs/TOUCH.md.  The CST816S does the gesture
 * recognition in hardware; we only translate (state, gesture, hit-region)
 * into an action.
 */
#pragma once

#include <stdint.h>

/* The face the box is showing.  Global scope to match the rest of the
 * firmware (every module says `UiState::Idle`). */
enum class UiState : uint8_t {
  Boot,        /* splash, before Wi-Fi is up        */
  Wifi,        /* looking for the access point      */
  Idle,        /* connected, waiting for the button */
  Listening,   /* button held / tap-to-talk, mic on */
  Thinking,    /* server is working on the answer   */
  Speaking,    /* playing TTS, mouth follows level  */
  Reading,     /* long answer is being paged        */
  Menu,        /* parent settings screen            */
  Error        /* transient problem, child-friendly */
};

namespace gesture {

/* GestureID register (0x01) values — see docs/TOUCH.md. */
enum class Gesture : uint8_t {
  None        = 0x00,
  SlideUp     = 0x01,
  SlideDown   = 0x02,
  SlideLeft   = 0x03,
  SlideRight  = 0x04,
  SingleClick = 0x05,
  DoubleClick = 0x0B,
  LongPress   = 0x0C
};

/* Where the touch landed.  Resolved by sensors.cpp hit-testing and consumed
 * both here and by display.cpp (which draws the same layout). */
enum class Region : uint8_t {
  None,
  Face,         /* anywhere on the face that is not an ear or the mouth */
  EarL, EarR,   /* the two ear blobs                                    */
  Mouth,
  StripPrev,    /* control strip, left   (repeat / prev-page)           */
  StripTalk,    /* control strip, middle (talk / stop / cancel / repeat)*/
  StripVolume,  /* control strip, right  (volume / next-page)           */
  MenuZone      /* bottom-right 60x60 corner                            */
};

/* What the firmware should do.  Every Action maps to exactly one effect in
 * main.cpp; several are aliases on the wire (Repeat == {"type":"repeat"}). */
enum class Action : uint8_t {
  None,
  VolumeUp,        /* slide up          -> volume +10 %, HUD           */
  VolumeDown,      /* slide down        -> volume -10 %, HUD           */
  ShowVolumeHud,   /* volume button     -> open HUD without stepping   */
  OpenMenu,        /* 3 s hold in the corner                           */
  ContextLongPress,/* long press that is not a corner hold             */
  StartListening,  /* idle click / talk button                         */
  EndUtterance,    /* listening click  -> speech_end                   */
  Cancel,          /* thinking / listening cancel -> {"type":"cancel"} */
  BargeIn,         /* speaking click   -> stop + start listening       */
  StopSpeaking,    /* speaking long    -> stop, go idle                */
  Repeat,          /* replay the answer -> {"type":"repeat"}           */
  PagePrev,        /* reading: previous page                           */
  PageNext,        /* reading: next page                               */
  ActivateItem,    /* menu: activate the selected item                 */
  MenuMoveUp,      /* menu: move selection up                          */
  MenuMoveDown,    /* menu: move selection down                        */
  MenuExit,        /* menu: leave (long press)                         */
  WiggleEar,       /* playful: ear tap                                 */
  MouthHmm         /* playful: mouth tap -> local "hm?"                */
};

/*
 * The whole interaction table, as one pure function.
 *
 *   state            current face
 *   g                gesture decoded from the CST816S
 *   region           hit-tested region of the gesture's point
 *   menuHoldReached  true once a finger has been held in Region::MenuZone for
 *                    CFG_MENU_HOLD_MS (the corner needs a 3 s hold; the
 *                    hardware long press fires at 2 s, so the extra second is
 *                    measured in firmware and passed in here)
 *
 * Returns the Action the state machine should perform.
 */
Action decide(UiState state, Gesture g, Region region, bool menuHoldReached);

/* Human-readable Action name — used by the host test and the serial console. */
const char *actionName(Action a);

/* Human-readable UiState / Gesture / Region name, for logging + tests. */
const char *stateName(UiState s);
const char *gestureName(Gesture g);
const char *regionName(Region r);

}  // namespace gesture
