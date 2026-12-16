/*
 * gesture_test.cpp — host unit test for the pure interaction table.
 *
 * Compiles the REAL src/gesture.cpp (no stubs, no Arduino) and runs a table of
 * (state, gesture, hit-region, menu-hold) -> expected Action cases taken from
 * docs/TOUCH.md.  This is the highest-value verification available without
 * hardware: it proves the interaction logic, which is otherwise untestable
 * until the box is flashed.
 *
 *   g++ -std=gnu++20 -Wall -Wextra -I ../../include \
 *       ../../src/gesture.cpp gesture_test.cpp -o gesture_test && ./gesture_test
 */
#include <cstdio>
#include <cstdlib>

#include "gesture.h"

using gesture::Action;
using gesture::Gesture;
using gesture::Region;
using gesture::decide;

struct Case {
  UiState state;
  Gesture g;
  Region  r;
  bool    menuHold;
  Action  want;
};

static int failures = 0;
static int total = 0;

static void check(const Case &c) {
  total++;
  const Action got = decide(c.state, c.g, c.r, c.menuHold);
  const bool ok = (got == c.want);
  if (!ok) failures++;
  printf("%-4s %-9s %-9s %-11s hold=%-5s -> %-14s (want %s)\n",
         ok ? "PASS" : "FAIL",
         gesture::stateName(c.state), gesture::gestureName(c.g),
         gesture::regionName(c.r), c.menuHold ? "yes" : "no",
         gesture::actionName(got), gesture::actionName(c.want));
}

int main() {
  const Case cases[] = {
      /* ---- global: volume slides --------------------------------- */
      {UiState::Idle,      Gesture::SlideUp,     Region::Face, false, Action::VolumeUp},
      {UiState::Idle,      Gesture::SlideDown,   Region::Face, false, Action::VolumeDown},
      {UiState::Speaking,  Gesture::SlideUp,     Region::Face, false, Action::VolumeUp},
      {UiState::Listening, Gesture::SlideDown,   Region::Face, false, Action::VolumeDown},

      /* ---- global: parent-menu corner (3 s hold) ----------------- */
      {UiState::Idle,      Gesture::LongPress,   Region::MenuZone, true,  Action::OpenMenu},
      {UiState::Idle,      Gesture::LongPress,   Region::MenuZone, false, Action::None},
      {UiState::Speaking,  Gesture::LongPress,   Region::MenuZone, true,  Action::OpenMenu},
      {UiState::Idle,      Gesture::LongPress,   Region::Face,     false, Action::ContextLongPress},

      /* ---- idle -------------------------------------------------- */
      {UiState::Idle,      Gesture::SingleClick, Region::Face, false, Action::StartListening},
      {UiState::Idle,      Gesture::DoubleClick, Region::Face, false, Action::Repeat},

      /* ---- listening --------------------------------------------- */
      {UiState::Listening, Gesture::SingleClick, Region::Face, false, Action::EndUtterance},
      {UiState::Listening, Gesture::DoubleClick, Region::Face, false, Action::Cancel},
      {UiState::Listening, Gesture::LongPress,   Region::Face, false, Action::Cancel},

      /* ---- thinking ---------------------------------------------- */
      {UiState::Thinking,  Gesture::SingleClick, Region::Face, false, Action::Cancel},
      {UiState::Thinking,  Gesture::DoubleClick, Region::Face, false, Action::Cancel},
      {UiState::Thinking,  Gesture::LongPress,   Region::Face, false, Action::Cancel},

      /* ---- speaking ---------------------------------------------- */
      {UiState::Speaking,  Gesture::SingleClick, Region::Face, false, Action::BargeIn},
      {UiState::Speaking,  Gesture::DoubleClick, Region::Face, false, Action::Repeat},
      {UiState::Speaking,  Gesture::LongPress,   Region::Face, false, Action::StopSpeaking},
      {UiState::Speaking,  Gesture::SlideLeft,   Region::Face, false, Action::PagePrev},
      {UiState::Speaking,  Gesture::SlideRight,  Region::Face, false, Action::PageNext},

      /* ---- reading ----------------------------------------------- */
      {UiState::Reading,   Gesture::SingleClick, Region::Face, false, Action::PageNext},
      {UiState::Reading,   Gesture::DoubleClick, Region::Face, false, Action::Repeat},
      {UiState::Reading,   Gesture::SlideLeft,   Region::Face, false, Action::PagePrev},
      {UiState::Reading,   Gesture::SlideRight,  Region::Face, false, Action::PageNext},

      /* ---- menu -------------------------------------------------- */
      {UiState::Menu,      Gesture::SingleClick, Region::Face, false, Action::ActivateItem},
      {UiState::Menu,      Gesture::SlideUp,     Region::Face, false, Action::MenuMoveUp},
      {UiState::Menu,      Gesture::SlideDown,   Region::Face, false, Action::MenuMoveDown},
      {UiState::Menu,      Gesture::LongPress,   Region::Face, false, Action::MenuExit},

      /* ---- on-screen strip buttons ------------------------------- */
      {UiState::Idle,      Gesture::SingleClick, Region::StripTalk,   false, Action::StartListening},
      {UiState::Idle,      Gesture::SingleClick, Region::StripPrev,   false, Action::Repeat},
      {UiState::Idle,      Gesture::SingleClick, Region::StripVolume, false, Action::ShowVolumeHud},
      {UiState::Speaking,  Gesture::SingleClick, Region::StripTalk,   false, Action::BargeIn},
      {UiState::Thinking,  Gesture::SingleClick, Region::StripTalk,   false, Action::Cancel},
      {UiState::Listening, Gesture::SingleClick, Region::StripTalk,   false, Action::EndUtterance},
      {UiState::Reading,   Gesture::SingleClick, Region::StripPrev,   false, Action::PagePrev},
      {UiState::Reading,   Gesture::SingleClick, Region::StripTalk,   false, Action::Repeat},
      {UiState::Reading,   Gesture::SingleClick, Region::StripVolume, false, Action::PageNext},
      /* the corner click is the volume button; the hold is the menu */
      {UiState::Idle,      Gesture::SingleClick, Region::MenuZone,    false, Action::ShowVolumeHud},
      {UiState::Idle,      Gesture::SingleClick, Region::MenuZone,    true,  Action::OpenMenu},

      /* ---- playful touches --------------------------------------- */
      {UiState::Idle,      Gesture::SingleClick, Region::EarL,  false, Action::WiggleEar},
      {UiState::Idle,      Gesture::SingleClick, Region::EarR,  false, Action::WiggleEar},
      {UiState::Idle,      Gesture::SingleClick, Region::Mouth, false, Action::MouthHmm},
  };

  for (const Case &c : cases) check(c);

  printf("\n%d/%d cases passed, %d failed\n", total - failures, total, failures);
  return failures == 0 ? 0 : 1;
}
