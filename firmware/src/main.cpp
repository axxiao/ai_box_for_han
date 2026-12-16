/*
 * main.cpp — Han's AI Box firmware entry point.
 *
 * Responsibilities:
 *   - bring up every subsystem (touch, display, audio, Wi-Fi via captive
 *     portal, network)
 *   - own the interaction state machine: touch gestures from the CST816S and
 *     the physical push-to-talk button both feed one gesture->action table
 *     (gesture.cpp), which is unit-tested on the host
 *   - drive the face / strip / HUD / pager / menu at a fixed frame rate
 *   - expose a small serial console (now a fallback, not the setup path)
 *   - keep the task watchdog fed
 *
 * THIS FILE IS A THIN CLIENT.  There is deliberately no speech recognition,
 * no wake word and no language model anywhere in this firmware.
 */
#include <Arduino.h>
#include <esp_task_wdt.h>

#include "app.h"
#include "audio.h"
#include "config.h"
#include "display.h"
#include "gesture.h"
#include "net.h"
#include "sensors.h"
#include "settings.h"
#include "wifi_setup.h"

/* ------------------------------------------------------------------ *
 *  Shared globals (declared in app.h)                                 *
 * ------------------------------------------------------------------ */
volatile UiState g_uiState      = UiState::Boot;
volatile bool    g_captureActive = false;
volatile float   g_playLevel     = 0.0f;
volatile bool    g_buttonDown    = false;
volatile bool    g_wifiUp        = false;
volatile bool    g_wsUp          = false;
volatile bool    g_answerFinal   = false;

QueueHandle_t g_capQ  = nullptr;
QueueHandle_t g_playQ = nullptr;

portMUX_TYPE g_textMux = portMUX_INITIALIZER_UNLOCKED;
char         g_answerText[CFG_ANSWER_TEXT_LEN] = {0};

volatile uint32_t g_vbatMv = 0;

void appSetAnswerText(const char *s) {
  if (s == nullptr) s = "";
  portENTER_CRITICAL(&g_textMux);
  strlcpy(g_answerText, s, sizeof(g_answerText));
  portEXIT_CRITICAL(&g_textMux);
}

void appGetAnswerText(char *out, size_t n) {
  portENTER_CRITICAL(&g_textMux);
  strlcpy(out, g_answerText, n);
  portEXIT_CRITICAL(&g_textMux);
}

/* ------------------------------------------------------------------ *
 *  Local state                                                       *
 * ------------------------------------------------------------------ */
static bool     s_speechOpen   = false;
static uint32_t s_silenceSince = 0;
static uint32_t s_tailUntil    = 0;      /* capture tail deadline       */
static bool     s_tailPending  = false;
static uint32_t s_lastFrameMs  = 0;

/* Button debounce */
static bool     s_btnRaw       = false;
static bool     s_btnStable    = false;
static uint32_t s_btnChangeMs  = 0;

/* Touch-driven UI state */
static bool     s_reading       = false;  /* answer is multi-page         */
static uint16_t s_page          = 0;
static uint32_t s_lastInputMs   = 0;      /* last touch/press, for reading idle */
static uint32_t s_lastActiveMs  = 0;      /* last input, for screen timeout     */
static bool     s_menuOpen      = false;
static uint8_t  s_menuSel       = 0;
static uint32_t s_hudUntil      = 0;      /* volume HUD deadline          */
static uint32_t s_earWiggleUntil = 0;
static bool     s_menuOpenedThisHold = false;

/* ------------------------------------------------------------------ *
 *  Watchdog                                                          *
 * ------------------------------------------------------------------ */
static void initWatchdog() {
  esp_task_wdt_config_t cfg = {};
  cfg.timeout_ms     = CFG_WDT_TIMEOUT_MS;
  cfg.idle_core_mask = 0;              /* single core: watch the idle task */
  cfg.trigger_panic  = true;

  esp_err_t err = esp_task_wdt_init(&cfg);
  if (err == ESP_ERR_INVALID_STATE) {
    /* The Arduino core already started the TWDT; just retune it. */
    esp_task_wdt_reconfigure(&cfg);
  }
  esp_task_wdt_add(nullptr);
}

/* ------------------------------------------------------------------ *
 *  Effective state for gesture decisions                              *
 * ------------------------------------------------------------------ */
static UiState effState() {
  if (s_menuOpen) return UiState::Menu;
  if (s_reading)  return UiState::Reading;
  return g_uiState;
}

/* ------------------------------------------------------------------ *
 *  Listening / speaking transitions                                  *
 * ------------------------------------------------------------------ */
static void beginListening(bool bargeIn) {
  if (bargeIn) {
    net::send(net::Msg::BargeIn);
    audio::playbackFlush();
    g_playLevel = 0.0f;
  }
  net::send(net::Msg::SpeechStart);
  s_speechOpen   = true;
  s_silenceSince = 0;
  s_tailPending  = false;
  s_reading      = false;      /* a new turn starts fresh                */
  s_page         = 0;
  g_captureActive = true;
  g_uiState       = UiState::Listening;
  Serial.println("[ui] listening");
}

static void endListening() {
  if (s_speechOpen) {
    net::send(net::Msg::SpeechEnd);
    s_speechOpen = false;
  }
  g_captureActive = false;
  if (g_uiState == UiState::Listening) g_uiState = UiState::Thinking;
  Serial.println("[ui] listening stopped");
}

/* ------------------------------------------------------------------ *
 *  Parent-menu actions                                               *
 * ------------------------------------------------------------------ */
static void openMenu() {
  s_menuOpen = true;
  s_menuSel  = 0;
  g_uiState  = UiState::Menu;
  Serial.println("[ui] parent menu opened");
}

static void closeMenu() {
  s_menuOpen = false;
  g_uiState  = UiState::Idle;
  Serial.println("[ui] parent menu closed");
}

/* One tap on the selected item cycles / toggles its value — there is no
 * keyboard on a 240x280 screen. */
static void menuActivate(uint8_t sel) {
  const settings::State &st = settings::get();
  switch (sel) {
    case 0: {   /* Volume limit: +10 %, wrap 20..100 */
      int v = st.volumeLimit + 10;
      if (v > CFG_VOL_LIMIT_MAX) v = CFG_VOL_LIMIT_MIN;
      settings::setVolumeLimit((uint8_t)v);
      break;
    }
    case 1: {   /* Brightness: +10 %, wrap 10..100 */
      int v = st.brightness + 10;
      if (v > CFG_BRIGHT_MAX) v = CFG_BRIGHT_MIN;
      settings::setBrightness((uint8_t)v);
      break;
    }
    case 2: {   /* Mute hours: off -> 20-07 -> 21-07 -> 19-08 -> off */
      if (!st.muteEnabled)            settings::setMute(true, 20 * 60, 7 * 60);
      else if (st.muteStartMin == 20 * 60) settings::setMute(true, 21 * 60, 7 * 60);
      else if (st.muteStartMin == 21 * 60) settings::setMute(true, 19 * 60, 8 * 60);
      else                            settings::setMute(false, 21 * 60, 7 * 60);
      break;
    }
    case 3:   /* Language */
      settings::setLanguage(st.language == settings::Lang::English
                                ? settings::Lang::Chinese
                                : settings::Lang::English);
      break;
    case 4:   /* WiFi setup: leave the menu and re-enter the portal */
      closeMenu();
      Serial.println("[ui] entering WiFi setup portal");
      wifi_setup::runPortal();          /* reboots on success */
      break;
    case 5:   /* Session stats — display only */
      break;
    case 6:   /* Reset */
      settings::resetStats();
      Serial.println("[ui] stats + volume reset");
      break;
    case 7:   /* Exit */
      closeMenu();
      break;
    default: break;
  }
}

/* ------------------------------------------------------------------ *
 *  Gesture -> action dispatcher                                      *
 * ------------------------------------------------------------------ */
static void performAction(gesture::Action a, uint32_t now) {
  using gesture::Action;
  /* Any real input counts as activity for the reading-idle and screen timers. */
  if (a != Action::None) { s_lastInputMs = now; s_lastActiveMs = now; }

  switch (a) {
    case Action::None: break;

    case Action::VolumeUp:
      settings::volumeStep(+CFG_VOL_STEP_PCT);
      s_hudUntil = now + CFG_VOL_HUD_MS;
      break;
    case Action::VolumeDown:
      settings::volumeStep(-CFG_VOL_STEP_PCT);
      s_hudUntil = now + CFG_VOL_HUD_MS;
      break;
    case Action::ShowVolumeHud:
      s_hudUntil = now + CFG_VOL_HUD_MS;
      break;

    case Action::OpenMenu: openMenu(); break;
    case Action::MenuExit: closeMenu(); break;
    case Action::ActivateItem: menuActivate(s_menuSel); break;
    case Action::MenuMoveUp:
      s_menuSel = (s_menuSel + settings::menuItemCount() - 1) %
                  settings::menuItemCount();
      break;
    case Action::MenuMoveDown:
      s_menuSel = (s_menuSel + 1) % settings::menuItemCount();
      break;

    case Action::StartListening:
      if (g_wsUp) beginListening(/*bargeIn=*/false);
      else Serial.println("[ui] talk ignored: not connected");
      break;
    case Action::EndUtterance: endListening(); break;

    case Action::Cancel:
      net::send(net::Msg::Cancel);
      audio::playbackFlush();
      s_speechOpen = false;
      s_tailPending = false;
      g_captureActive = false;
      g_playLevel = 0.0f;
      g_uiState = UiState::Idle;
      Serial.println("[ui] cancelled");
      break;

    case Action::BargeIn:
      if (g_wsUp) beginListening(/*bargeIn=*/true);
      break;
    case Action::StopSpeaking:
      audio::playbackFlush();
      g_playLevel = 0.0f;
      g_uiState = UiState::Idle;
      Serial.println("[ui] stopped speaking");
      break;

    case Action::Repeat:
      /* Replay the previous answer — the server resends text + audio (we
       * cannot buffer a whole answer locally). */
      if (g_wsUp) {
        net::send(net::Msg::Repeat);
        g_uiState = UiState::Thinking;
        Serial.println("[ui] repeat");
      }
      break;

    case Action::PagePrev:
      if (s_page > 0) s_page--;
      break;
    case Action::PageNext:
      s_page++;   /* clamped to pages-1 when the frame is built */
      break;

    case Action::ContextLongPress:
      /* Only meaningful in reading mode: leave the text pager. */
      if (s_reading) { s_reading = false; s_page = 0; g_uiState = UiState::Idle; }
      break;

    case Action::WiggleEar:
      s_earWiggleUntil = now + CFG_EAR_WIGGLE_MS;
      break;
    case Action::MouthHmm:
      audio::playLocalTone(320, CFG_HM_MS);   /* local, no server trip */
      break;
  }
}

/* ------------------------------------------------------------------ *
 *  Touch: drain the CST816S event queue + the 3 s corner hold         *
 * ------------------------------------------------------------------ */
/* Bring the panel back and force a full redraw on the next loop. Cheap to call
 * when it is already awake. */
static void wakeScreen(uint32_t now) {
  s_lastActiveMs = now;
  s_lastInputMs  = now;
  if (!disp::screenOn()) {
    disp::setScreenOn(true);
    s_lastFrameMs = 0;              /* render immediately, do not wait a frame */
  }
}

static void handleTouch(uint32_t now) {
  /* Energy saving: while the screen is blank the first touch only wakes it.
   * Swallowing that touch matters - otherwise a waking poke also fires the
   * region's action and starts a recording nobody asked for. */
  if (!disp::screenOn()) {
    bool touched = sensors::touchHeld();
    sensors::TouchEvent discard;
    while (sensors::popEvent(discard)) touched = true;   /* drain */
    if (touched) wakeScreen(now);
    return;
  }

  sensors::TouchEvent ev;
  while (sensors::popEvent(ev)) {
    const gesture::Action a =
        gesture::decide(effState(), ev.gesture, ev.region, /*menuHold=*/false);
    if (a != gesture::Action::None) {
      Serial.printf("[touch] %s @ %u,%u (%s) -> %s\n",
                    gesture::gestureName(ev.gesture), ev.x, ev.y,
                    gesture::regionName(ev.region), gesture::actionName(a));
      performAction(a, now);
    }
  }

  /* Parent menu: a 3 s hold in the bottom-right corner.  The hardware long
   * press fires at 2 s (and is swallowed for the corner by gesture::decide),
   * so we measure the full hold from the finger-down edge here. */
  if (sensors::touchHeld()) {
    if (!s_menuOpen && !s_menuOpenedThisHold &&
        sensors::hitTest(sensors::touchX(), sensors::touchY()) ==
            gesture::Region::MenuZone &&
        sensors::touchDownMs() != 0 &&
        (uint32_t)(now - sensors::touchDownMs()) >= CFG_MENU_HOLD_MS) {
      const gesture::Action a = gesture::decide(
          effState(), gesture::Gesture::None, gesture::Region::MenuZone,
          /*menuHold=*/true);
      if (a != gesture::Action::None) {
        performAction(a, now);
        s_menuOpenedThisHold = true;
      }
    }
  } else {
    s_menuOpenedThisHold = false;
  }
}

/* ------------------------------------------------------------------ *
 *  Physical push-to-talk button (GPIO21) — hold to talk                *
 * ------------------------------------------------------------------ */
static void handleButton(uint32_t now) {
  const bool raw = (digitalRead(CFG_PIN_BTN_TALK) == LOW);
  if (raw != s_btnRaw) {
    s_btnRaw = raw;
    s_btnChangeMs = now;
  } else if (s_btnChangeMs && (uint32_t)(now - s_btnChangeMs) >= 15 &&
             raw != s_btnStable) {
    s_btnStable = raw;
    s_btnChangeMs = 0;
  }

  if (s_btnStable && !g_buttonDown) {
    g_buttonDown = true;
    /* A press is deliberate: wake the screen and let it through, so pressing a
     * blank box starts talking instead of needing a second press. */
    wakeScreen(now);
    if (!g_wsUp) {
      Serial.println("[ui] talk ignored: not connected");
    } else if (g_uiState == UiState::Speaking) {
      beginListening(/*bargeIn=*/true);
    } else if (g_uiState == UiState::Idle || g_uiState == UiState::Error ||
               s_reading) {
      beginListening(/*bargeIn=*/false);
    }
  } else if (!s_btnStable && g_buttonDown) {
    g_buttonDown = false;
    if (g_captureActive) {
      /* Keep streaming for a short tail so the end of the sentence is not
       * clipped, then close the utterance. */
      s_tailPending = true;
      s_tailUntil   = now + CFG_TALK_TAIL_MS;
    }
  }

  /* ---- capture tail ------------------------------------------------ */
  if (s_tailPending && (int32_t)(now - s_tailUntil) >= 0) {
    s_tailPending = false;
    endListening();
  }

  /* ---- local energy VAD: OPEN hint only ----------------------------
   * This is a push-to-talk box: the utterance ends when the button is
   * released (see the capture tail above). The local VAD used to also send
   * speech_end on trailing silence, which closed the turn mid-sentence - the
   * server treats that as authoritative, so Whisper received a fragment and
   * returned an empty transcript. speech_start survives because opening early
   * genuinely helps latency; nothing here may END the turn. */
  if (g_captureActive) {
    const uint32_t rms = audio::micRms();
    if (rms >= CFG_VAD_OPEN_RMS) {
      s_silenceSince = 0;
      if (!s_speechOpen) {
        net::send(net::Msg::SpeechStart);
        s_speechOpen = true;
      }
    }
  }
}

/* ------------------------------------------------------------------ *
 *  Serial console — a fallback, not the setup path                    *
 * ------------------------------------------------------------------ */
static char s_line[128];
static size_t s_lineLen = 0;

static void printHelp() {
  Serial.println();
  Serial.println("Han's AI Box — serial console");
  Serial.println("  show                     print network settings");
  Serial.println("  settings                 print volume/brightness/mute/lang");
  Serial.println("  wifi <ssid> <password>   set WLAN credentials");
  Serial.println("  server <host> <port>     set WebSocket server");
  Serial.println("  save                     persist network settings to NVS");
  Serial.println("  vol <0-100>              playback volume");
  Serial.println("  bl  <0-100>              display backlight");
  Serial.println("  lang <en|zh>             language");
  Serial.println("  portal                   run the WiFi captive portal");
  Serial.println("  reboot                   restart the box");
  Serial.println();
}

static void printSettings() {
  const settings::State &st = settings::get();
  Serial.printf("  volume      : %u%% (limit %u%%)\n", st.volume, st.volumeLimit);
  Serial.printf("  brightness  : %u%%\n", st.brightness);
  Serial.printf("  language    : %s\n",
                st.language == settings::Lang::Chinese ? "zh" : "en");
  Serial.printf("  mute hours  : %s\n", st.muteEnabled ? "on" : "off");
  Serial.printf("  clock       : %s\n", settings::clockValid() ? "valid" : "unset");
  if (settings::clockValid())
    Serial.printf("  local time  : %02d:%02d\n", settings::nowMinuteOfDay() / 60,
                  settings::nowMinuteOfDay() % 60);
  Serial.printf("  turns       : %lu (since reset)\n",
                (unsigned long)st.turnsSinceReset);
}

static void handleLine(char *line) {
  char *cmd = strtok(line, " \t\r\n");
  if (cmd == nullptr) return;

  if (strcmp(cmd, "help") == 0) {
    printHelp();
  } else if (strcmp(cmd, "show") == 0) {
    net::printConfig();
  } else if (strcmp(cmd, "settings") == 0) {
    printSettings();
  } else if (strcmp(cmd, "wifi") == 0) {
    char *ssid = strtok(nullptr, " \t\r\n");
    char *pass = strtok(nullptr, " \t\r\n");
    if (net::setWifi(ssid, pass)) Serial.println("ok — run 'save' then 'reboot'");
    else Serial.println("usage: wifi <ssid> <password>");
  } else if (strcmp(cmd, "server") == 0) {
    char *host = strtok(nullptr, " \t\r\n");
    char *port = strtok(nullptr, " \t\r\n");
    if (net::setServer(host, port ? (uint16_t)atoi(port) : 0))
      Serial.println("ok — run 'save' then 'reboot'");
    else Serial.println("usage: server <host> <port>");
  } else if (strcmp(cmd, "save") == 0) {
    net::saveConfig();
  } else if (strcmp(cmd, "vol") == 0) {
    char *v = strtok(nullptr, " \t\r\n");
    if (v) { settings::setVolume((uint8_t)atoi(v)); Serial.println("ok"); }
  } else if (strcmp(cmd, "bl") == 0) {
    char *v = strtok(nullptr, " \t\r\n");
    if (v) { settings::setBrightness((uint8_t)atoi(v)); Serial.println("ok"); }
  } else if (strcmp(cmd, "lang") == 0) {
    char *v = strtok(nullptr, " \t\r\n");
    if (v) settings::setLanguage(strcmp(v, "zh") == 0
                                     ? settings::Lang::Chinese
                                     : settings::Lang::English);
    Serial.println("ok");
  } else if (strcmp(cmd, "portal") == 0) {
    Serial.println("entering portal...");
    wifi_setup::runPortal();
  } else if (strcmp(cmd, "reboot") == 0) {
    Serial.println("rebooting...");
    delay(50);
    ESP.restart();
  } else {
    Serial.printf("unknown command '%s' — try 'help'\n", cmd);
  }
}

static void serialConsole() {
  while (Serial.available()) {
    const int c = Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      s_line[s_lineLen] = '\0';
      if (s_lineLen) handleLine(s_line);
      s_lineLen = 0;
      continue;
    }
    if (s_lineLen < sizeof(s_line) - 1) s_line[s_lineLen++] = (char)c;
  }
}

/* ------------------------------------------------------------------ *
 *  Frame assembly                                                     *
 * ------------------------------------------------------------------ */
static void renderFrame(uint32_t now) {
  char text[CFG_ANSWER_TEXT_LEN];
  appGetAnswerText(text, sizeof(text));

  /* Promote to reading mode as soon as the answer needs more than one page. */
  const uint16_t pages = disp::pageCount(text);
  if (pages > 1 && !s_reading && g_uiState != UiState::Listening) {
    s_reading = true;
    s_page = 0;
    s_lastInputMs = now;
  }
  if (s_page >= pages) s_page = pages ? pages - 1 : 0;

  UiState st = g_uiState;
  if (!g_wifiUp) st = UiState::Wifi;
  if (!g_wsUp && g_wifiUp && st == UiState::Idle) st = UiState::Wifi;

  disp::Frame f = {};
  f.state       = st;
  f.nowMs       = now;
  f.level       = g_playLevel;
  f.text        = text;
  f.battMv      = g_vbatMv;
  f.reading     = s_reading;
  f.page        = s_page;
  f.pages       = pages;
  f.volumeHud   = (now < s_hudUntil) && !s_menuOpen;
  f.volumePct   = settings::volumePercent();
  f.volumeLimit = settings::get().volumeLimit;
  f.menuOpen    = s_menuOpen;
  f.menuSel     = s_menuSel;
  f.earWiggle   = (now < s_earWiggleUntil);
  f.eyeTrack    = (!s_menuOpen && !s_reading && g_uiState == UiState::Idle &&
                   sensors::touchHeld() &&
                   sensors::hitTest(sensors::touchX(), sensors::touchY()) ==
                       gesture::Region::Face);
  f.eyeTrackX   = (int16_t)sensors::touchX();
  f.eyeTrackY   = (int16_t)sensors::touchY();

  disp::render(f);
}

/* ------------------------------------------------------------------ *
 *  Arduino entry points                                               *
 * ------------------------------------------------------------------ */
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\n=== Han's AI Box  fw %s  device %s ===\n", CFG_FW_VERSION,
                CFG_DEVICE_ID);
  Serial.println("Thin client: mic -> WebSocket -> server -> TTS -> speaker");

  pinMode(CFG_PIN_BTN_TALK, INPUT_PULLUP);

  initWatchdog();

  settings::begin();
  sensors::begin();
  disp::begin();
  {
    disp::Frame boot = {};
    boot.state = UiState::Boot;
    boot.nowMs = millis();
    disp::render(boot);
  }

  const bool audioOk = audio::begin();
  if (!audioOk) {
    Serial.println("[fatal] audio init failed — running UI-only");
    g_uiState = UiState::Error;
  }

  /* Wi-Fi: use stored credentials, or raise the captive portal.  This is the
   * replacement for the v1 serial-cable setup path. */
  wifi_setup::ensureConnectedOrPortal(15000);

  net::begin();
  net::printConfig();
  printSettings();
  printHelp();

  if (audioOk) audio::startTasks();
  net::startTask();
}

void loop() {
  const uint32_t now = millis();

  sensors::poll(now);
  handleTouch(now);
  handleButton(now);
  serialConsole();

  /* Reading mode is transient: return to the main face after a minute with no
   * input, so the box never sits on page 1 of an old answer. The timer is held
   * off while it is talking, so a long answer cannot drop the page out from
   * under Han mid-sentence. */
  if (g_uiState == UiState::Speaking) {
    s_lastInputMs = now;
  } else if (s_reading &&
             (uint32_t)(now - s_lastInputMs) >= CFG_READ_IDLE_MS) {
    s_reading = false;
    s_page    = 0;
    Serial.println("[ui] reading idle -> main face");
  }

  /* Energy saving: blank the panel after 3 minutes with no input. Never while
   * it is talking, listening, holding the menu open or mid-press - each of
   * those means someone is standing there. */
  if (g_uiState == UiState::Speaking || g_uiState == UiState::Listening ||
      s_menuOpen || g_buttonDown) {
    s_lastActiveMs = now;
  } else if (disp::screenOn() &&
             (uint32_t)(now - s_lastActiveMs) >= CFG_SCREEN_OFF_MS) {
    disp::setScreenOn(false);
  }

  /* No point pushing pixels at a dark panel - every band is a full-width SPI
   burst. wakeScreen() sets s_lastFrameMs = 0 so this fires immediately. */
  if (disp::screenOn() &&
      (uint32_t)(now - s_lastFrameMs) >= (1000u / CFG_FACE_FPS)) {
    s_lastFrameMs = now;
    renderFrame(now);
  }

  esp_task_wdt_reset();
  delay(1);
}
