/*
 * gesture.cpp — the pure interaction table from docs/TOUCH.md.
 *
 * No Arduino, no I2C, no display: just (state, gesture, region) -> Action.
 * This is the file the host unit-test compiles; keeping the logic here means
 * the thing we test on the host is byte-for-byte the thing we ship.
 */
#include "gesture.h"

namespace gesture {

Action decide(UiState state, Gesture g, Region region, bool menuHoldReached) {
  /* --- the parent-menu corner is checked before anything else ---------- *
   * A 3 s hold in the bottom-right 60x60 corner opens the menu from ANY
   * state (main.cpp measures the hold and raises this flag).  It is only a
   * corner hold: the region test keeps it away from every other control. */
  if (menuHoldReached && region == Region::MenuZone) return Action::OpenMenu;

  switch (g) {
    /* ---- slides --------------------------------------------------- */
    case Gesture::SlideUp:
    case Gesture::SlideDown: {
      if (state == UiState::Menu) {
        return (g == Gesture::SlideUp) ? Action::MenuMoveUp
                                       : Action::MenuMoveDown;
      }
      /* Global: volume.  Works in every non-menu state. */
      return (g == Gesture::SlideUp) ? Action::VolumeUp : Action::VolumeDown;
    }

    case Gesture::SlideLeft:
    case Gesture::SlideRight: {
      if (state == UiState::Menu) {
        /* Either direction nudges the selection (up/down is the natural
         * axis on a 240x280 list). */
        return (g == Gesture::SlideLeft) ? Action::MenuMoveUp
                                         : Action::MenuMoveDown;
      }
      /* Horizontal slides only mean something when there is text to page:
       * while the box is talking, and while reading. */
      if (state == UiState::Speaking || state == UiState::Reading) {
        return (g == Gesture::SlideLeft) ? Action::PagePrev : Action::PageNext;
      }
      return Action::None;
    }

    /* ---- long press ---------------------------------------------- */
    case Gesture::LongPress: {
      if (region == Region::MenuZone) {
        /* The corner hold is owned by main.cpp's duration check, not by the
         * 2 s hardware gesture — swallow it here. */
        return Action::None;
      }
      switch (state) {
        case UiState::Listening: return Action::Cancel;
        case UiState::Thinking:  return Action::Cancel;
        case UiState::Speaking:  return Action::StopSpeaking;
        case UiState::Menu:      return Action::MenuExit;
        default:                 return Action::ContextLongPress;
      }
    }

    /* ---- single click -------------------------------------------- */
    case Gesture::SingleClick: {
      /* On-screen buttons win over the state default, so a tap always does
       * what the button under the finger is labelled to do. */
      switch (region) {
        case Region::StripVolume:
        case Region::MenuZone:   /* the corner sits on the volume button */
          /* Right button doubles as next-page in reading mode. */
          return (state == UiState::Reading) ? Action::PageNext
                                             : Action::ShowVolumeHud;

        case Region::StripTalk:
          switch (state) {
            case UiState::Idle:      return Action::StartListening;
            case UiState::Listening: return Action::EndUtterance;
            case UiState::Thinking:  return Action::Cancel;
            case UiState::Speaking:  return Action::BargeIn;
            case UiState::Reading:   return Action::Repeat;   /* middle = ⏮ */
            case UiState::Menu:      return Action::ActivateItem;
            default:                 return Action::None;
          }

        case Region::StripPrev:
          switch (state) {
            case UiState::Idle:      return Action::Repeat;
            case UiState::Speaking:  return Action::Repeat;
            case UiState::Reading:   return Action::PagePrev;
            default:                 return Action::None;
          }

        case Region::EarL:
        case Region::EarR:  return Action::WiggleEar;
        case Region::Mouth: return Action::MouthHmm;

        default:
          break;   /* Face / None / MenuZone -> state default below */
      }

      switch (state) {
        case UiState::Idle:      return Action::StartListening;
        case UiState::Listening: return Action::EndUtterance;
        case UiState::Thinking:  return Action::Cancel;
        case UiState::Speaking:  return Action::BargeIn;
        case UiState::Reading:   return Action::PageNext;
        case UiState::Menu:      return Action::ActivateItem;
        default:                 return Action::None;
      }
    }

    /* ---- double click -------------------------------------------- */
    case Gesture::DoubleClick: {
      switch (state) {
        case UiState::Idle:      return Action::Repeat;   /* last answer  */
        case UiState::Listening: return Action::Cancel;
        case UiState::Thinking:  return Action::Cancel;
        case UiState::Speaking:  return Action::Repeat;   /* this answer  */
        case UiState::Reading:   return Action::Repeat;   /* replay audio */
        default:                 return Action::None;
      }
    }

    case Gesture::None:
    default:
      return Action::None;
  }
}

const char *actionName(Action a) {
  switch (a) {
    case Action::None:             return "None";
    case Action::VolumeUp:         return "VolumeUp";
    case Action::VolumeDown:       return "VolumeDown";
    case Action::ShowVolumeHud:    return "ShowVolumeHud";
    case Action::OpenMenu:         return "OpenMenu";
    case Action::ContextLongPress: return "ContextLongPress";
    case Action::StartListening:   return "StartListening";
    case Action::EndUtterance:     return "EndUtterance";
    case Action::Cancel:           return "Cancel";
    case Action::BargeIn:          return "BargeIn";
    case Action::StopSpeaking:     return "StopSpeaking";
    case Action::Repeat:           return "Repeat";
    case Action::PagePrev:         return "PagePrev";
    case Action::PageNext:         return "PageNext";
    case Action::ActivateItem:     return "ActivateItem";
    case Action::MenuMoveUp:       return "MenuMoveUp";
    case Action::MenuMoveDown:     return "MenuMoveDown";
    case Action::MenuExit:         return "MenuExit";
    case Action::WiggleEar:        return "WiggleEar";
    case Action::MouthHmm:         return "MouthHmm";
  }
  return "?";
}

const char *stateName(UiState s) {
  switch (s) {
    case UiState::Boot:      return "Boot";
    case UiState::Wifi:      return "Wifi";
    case UiState::Idle:      return "Idle";
    case UiState::Listening: return "Listening";
    case UiState::Thinking:  return "Thinking";
    case UiState::Speaking:  return "Speaking";
    case UiState::Reading:   return "Reading";
    case UiState::Menu:      return "Menu";
    case UiState::Error:     return "Error";
  }
  return "?";
}

const char *gestureName(Gesture g) {
  switch (g) {
    case Gesture::None:        return "None";
    case Gesture::SlideUp:     return "SlideUp";
    case Gesture::SlideDown:   return "SlideDown";
    case Gesture::SlideLeft:   return "SlideLeft";
    case Gesture::SlideRight:  return "SlideRight";
    case Gesture::SingleClick: return "SingleClick";
    case Gesture::DoubleClick: return "DoubleClick";
    case Gesture::LongPress:   return "LongPress";
  }
  return "?";
}

const char *regionName(Region r) {
  switch (r) {
    case Region::None:        return "None";
    case Region::Face:        return "Face";
    case Region::EarL:        return "EarL";
    case Region::EarR:        return "EarR";
    case Region::Mouth:       return "Mouth";
    case Region::StripPrev:   return "StripPrev";
    case Region::StripTalk:   return "StripTalk";
    case Region::StripVolume: return "StripVolume";
    case Region::MenuZone:    return "MenuZone";
  }
  return "?";
}

}  // namespace gesture
