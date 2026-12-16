/*
 * net.cpp — Wi-Fi (auto-reconnect with backoff), WebSocket client and the
 *           NVS-backed configuration store.
 *
 * Wire protocol (see docs/PROTOCOL.md):
 *   -> {"type":"hello","device":..,"fw":..,"rate":16000}   on connect
 *   -> binary 512-sample PCM16 frames                       while listening
 *   -> {"type":"speech_start"} / {"type":"speech_end"} / {"type":"barge_in"}
 *   -> {"type":"cancel"} / {"type":"repeat"}
 *   -> {"type":"playback_done"}                             when drained
 *   -> {"type":"status","rssi":..,"vbat_mv":..,"heap":..,"uptime_s":..}
 *   <- {"type":"state","value":"idle|listening|thinking|speaking|error"}
 *   <- {"type":"time","epoch":..,"tz_offset_min":..}        on connect
 *   <- binary 512-sample PCM16 TTS frames
 *   <- {"type":"text","value":"..","final":bool}
 *   <- {"type":"level","value":0.0..1.0}
 *   <- {"type":"error","value":"..","fatal":bool}
 */
#include "net.h"

#include <string.h>

#include <ArduinoJson.h>
#include <Preferences.h>
#include <WebSocketsClient.h>
#include <WiFi.h>

#include "audio.h"
#include "settings.h"

namespace net {

/* ------------------------------------------------------------------ *
 *  Configuration (NVS-backed, with compile-time defaults)             *
 * ------------------------------------------------------------------ */
static char     s_ssid[64]  = CFG_DEF_WIFI_SSID;
static char     s_pass[64]  = CFG_DEF_WIFI_PASS;
static char     s_host[64]  = CFG_DEF_SERVER_HOST;
static uint16_t s_port      = CFG_DEF_SERVER_PORT;

static Preferences s_prefs;

/* ------------------------------------------------------------------ *
 *  Runtime state                                                      *
 * ------------------------------------------------------------------ */
static WebSocketsClient s_ws;
static QueueHandle_t     s_ctlQ = nullptr;

static bool     s_wsStarted = false;

/* Audio frames accepted / dropped for the current answer. Reported when the
 * server returns to idle, so a truncated reply is visible as a number. */
static uint32_t s_audioFrames = 0;
static uint32_t s_audioDrops  = 0;
static uint32_t s_nextWifiAttempt = 0;
static uint32_t s_wifiBackoffMs   = 1000;
static uint32_t s_lastStatusMs    = 0;
static bool     s_wasPlaying      = false;

/* ------------------------------------------------------------------ *
 *  Outgoing message helpers (net task context only)                   *
 * ------------------------------------------------------------------ */
static void sendJson(const char *json) { s_ws.sendTXT(json); }

static void sendHello() {
  char buf[128];
  snprintf(buf, sizeof(buf),
           "{\"type\":\"hello\",\"device\":\"%s\",\"fw\":\"%s\",\"rate\":%d}",
           CFG_DEVICE_ID, CFG_FW_VERSION, CFG_SAMPLE_RATE);
  sendJson(buf);
}

static void sendStatus() {
  char buf[160];
  snprintf(buf, sizeof(buf),
           "{\"type\":\"status\",\"rssi\":%d,\"vbat_mv\":%lu,\"heap\":%lu,"
           "\"uptime_s\":%lu}",
           (int)WiFi.RSSI(), (unsigned long)g_vbatMv,
           (unsigned long)ESP.getFreeHeap(),
           (unsigned long)(millis() / 1000UL));
  sendJson(buf);
}

/* ------------------------------------------------------------------ *
 *  Incoming message handling (net task context)                       *
 * ------------------------------------------------------------------ */
static void handleText(uint8_t *payload, size_t len) {
  StaticJsonDocument<1024> doc;
  DeserializationError err = deserializeJson(doc, (const char *)payload, len);
  if (err) return;                       /* ignore malformed frames */

  const char *type = doc["type"];
  if (type == nullptr) return;

  if (strcmp(type, "state") == 0) {
    const char *v = doc["value"];
    if (v == nullptr) return;
    /* The server is authoritative, except that a held button always wins. */
    if (strcmp(v, "idle") == 0) {
      /* Report what we actually received for this answer, so a truncated reply
       * is visible as a number rather than a guess. */
      Serial.printf("[audio] answer end: %lu frames accepted (%lu ms of audio)"
                    ", %lu dropped\n",
                    (unsigned long)s_audioFrames,
                    (unsigned long)(s_audioFrames * CFG_FRAME_SAMPLES * 1000 /
                                    CFG_SAMPLE_RATE),
                    (unsigned long)s_audioDrops);
      s_audioFrames = 0;
      s_audioDrops  = 0;
      if (!g_buttonDown) g_uiState = UiState::Idle;
    } else if (strcmp(v, "listening") == 0) {
      g_uiState = UiState::Listening;
    } else if (strcmp(v, "thinking") == 0) {
      if (!g_buttonDown) g_uiState = UiState::Thinking;
    } else if (strcmp(v, "speaking") == 0) {
      g_uiState = UiState::Speaking;
    } else if (strcmp(v, "error") == 0) {
      g_uiState = UiState::Error;
    }
  } else if (strcmp(type, "time") == 0) {
    /* Wall-clock from the server on connect — no NTP, no public call.  Drives
     * the parent menu's mute hours (see settings.cpp). */
    const uint32_t epoch = doc["epoch"] | 0U;
    const int16_t  tz    = (int16_t)(int)(doc["tz_offset_min"] | 0);
    if (epoch != 0) settings::setTime(epoch, tz);
  } else if (strcmp(type, "text") == 0) {
    const char *v = doc["value"];
    if (v != nullptr) appSetAnswerText(v);
    g_answerFinal = (bool)(doc["final"] | false);
  } else if (strcmp(type, "level") == 0) {
    float lvl = doc["value"] | 0.0f;
    if (lvl < 0.0f) lvl = 0.0f;
    if (lvl > 1.0f) lvl = 1.0f;
    g_playLevel = lvl;
  } else if (strcmp(type, "error") == 0) {
    g_uiState = UiState::Error;
  }
}

static void handleBinary(uint8_t *payload, size_t len) {
  /* The server sends exactly 512-sample (1024-byte) PCM16 frames.  Anything
   * else is ignored rather than misinterpreted. */
  if (len != CFG_FRAME_SAMPLES * sizeof(int16_t)) {
    Serial.printf("[audio] odd frame len=%u (expected %u) -> ignored\n",
                  (unsigned)len, (unsigned)(CFG_FRAME_SAMPLES * sizeof(int16_t)));
    return;
  }
  if (g_playQ == nullptr) return;      /* audio init failed */

  /* Mute hours: drop incoming TTS rather than buffer it, so a muted box makes
   * no sound even mid-answer.  Fails open when the clock is not set. */
  if (settings::muted()) return;

  AudioFrame f;
  memcpy(f.pcm, payload, sizeof(f.pcm));
  /* Apply back-pressure instead of dropping. A zero timeout here silently threw
   * away the rest of the answer once the queue filled, which is what truncated
   * replies. The server now paces its sends, so this should rarely wait; when
   * it does, waiting is correct and a drop is not. */
  if (xQueueSend(g_playQ, &f, pdMS_TO_TICKS(250)) == pdTRUE) {
    s_audioFrames++;
  } else {
    s_audioDrops++;
  }
}

static void onWsEvent(WStype_t type, uint8_t *payload, size_t len) {
  switch (type) {
    case WStype_CONNECTED:
      g_wsUp = true;
      s_lastStatusMs = millis();
      sendHello();
      break;

    case WStype_DISCONNECTED:
      g_wsUp = false;
      g_playLevel = 0.0f;
      if (!g_buttonDown) g_uiState = g_wifiUp ? UiState::Idle : UiState::Wifi;
      break;

    case WStype_TEXT:
      handleText(payload, len);
      break;

    case WStype_BIN:
      handleBinary(payload, len);
      break;

    case WStype_ERROR:
      g_uiState = UiState::Error;
      break;

    default:
      break;   /* PING/PONG and fragments are handled by the library */
  }
}

/* ------------------------------------------------------------------ *
 *  Wi-Fi state machine (non-blocking, called from the net task)       *
 * ------------------------------------------------------------------ */
static void wifiTick() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!g_wifiUp) {
      g_wifiUp = true;
      s_wifiBackoffMs = 1000;
      if (g_uiState == UiState::Wifi || g_uiState == UiState::Boot)
        g_uiState = UiState::Idle;
      Serial.printf("[net] Wi-Fi up, ip=%s rssi=%d\n",
                    WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
    }
    return;
  }

  /* Dropped: tear the socket down and retry with exponential backoff. */
  if (g_wifiUp) {
    g_wifiUp = false;
    g_wsUp = false;
    g_uiState = UiState::Wifi;
    Serial.println("[net] Wi-Fi lost");
  }
  if (s_wsStarted) {
    s_ws.disconnect();
    s_wsStarted = false;
  }

  const uint32_t now = millis();
  if ((int32_t)(now - s_nextWifiAttempt) >= 0) {
    Serial.printf("[net] connecting to \"%s\" (backoff %lu ms)\n", s_ssid,
                  (unsigned long)s_wifiBackoffMs);
    WiFi.disconnect();
    WiFi.begin(s_ssid, s_pass);
    s_nextWifiAttempt = now + s_wifiBackoffMs;
    s_wifiBackoffMs *= 2;
    if (s_wifiBackoffMs > 60000) s_wifiBackoffMs = 60000;
  }
}

/* ------------------------------------------------------------------ *
 *  Control-message and capture drains (net task context)              *
 * ------------------------------------------------------------------ */
static void drainControlQueue() {
  Msg m;
  while (xQueueReceive(s_ctlQ, &m, 0) == pdTRUE) {
    switch (m) {
      case Msg::SpeechStart: sendJson("{\"type\":\"speech_start\"}"); break;
      case Msg::SpeechEnd:   sendJson("{\"type\":\"speech_end\"}");   break;
      case Msg::BargeIn:     sendJson("{\"type\":\"barge_in\"}");     break;
      case Msg::Cancel:      sendJson("{\"type\":\"cancel\"}");       break;
      case Msg::Repeat:      sendJson("{\"type\":\"repeat\"}");       break;
    }
  }
}

static void drainCaptureQueue() {
  if (g_capQ == nullptr) return;
  AudioFrame f;
  while (xQueueReceive(g_capQ, &f, 0) == pdTRUE) {
    if (g_wsUp) s_ws.sendBIN((uint8_t *)f.pcm, sizeof(f.pcm));
  }
}

static void playbackDoneTick() {
  if (g_playQ == nullptr) return;
  const bool playing = (uxQueueMessagesWaiting(g_playQ) > 0) ||
                       (audio::playbackBuffered() > 0);
  if (s_wasPlaying && !playing) sendJson("{\"type\":\"playback_done\"}");
  s_wasPlaying = playing;
}

/* ------------------------------------------------------------------ *
 *  Task                                                               *
 * ------------------------------------------------------------------ */
static void netTask(void *) {
  for (;;) {
    wifiTick();

    if (g_wifiUp) {
      if (!s_wsStarted) {
        s_ws.begin(s_host, s_port, CFG_WS_PATH);
        s_ws.onEvent(onWsEvent);
        s_ws.setReconnectInterval(2000);
        s_ws.enableHeartbeat(15000, 4000, 2);
        s_wsStarted = true;
      }
      s_ws.loop();
      drainControlQueue();
      drainCaptureQueue();

      const uint32_t now = millis();
      if (g_wsUp && (uint32_t)(now - s_lastStatusMs) >= CFG_STATUS_PERIOD_MS) {
        s_lastStatusMs = now;
        sendStatus();
      }
      playbackDoneTick();
    } else {
      /* Not associated: nothing to do but wait for the next attempt. */
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }

    vTaskDelay(pdMS_TO_TICKS(2));   /* yield; WS loop ~500 Hz is plenty */
  }
}

/* ------------------------------------------------------------------ *
 *  Public API                                                         *
 * ------------------------------------------------------------------ */
void begin() {
  s_prefs.begin(CFG_NVS_NAMESPACE, false);
  strlcpy(s_ssid, s_prefs.getString("ssid", CFG_DEF_WIFI_SSID).c_str(),
          sizeof(s_ssid));
  strlcpy(s_pass, s_prefs.getString("pass", CFG_DEF_WIFI_PASS).c_str(),
          sizeof(s_pass));
  strlcpy(s_host, s_prefs.getString("host", CFG_DEF_SERVER_HOST).c_str(),
          sizeof(s_host));
  s_port = s_prefs.getUShort("port", CFG_DEF_SERVER_PORT);
  s_prefs.end();

  WiFi.persistent(false);        /* we manage our own NVS keys */
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);          /* latency matters more than power here */
  WiFi.setAutoReconnect(false);  /* we run our own backoff state machine */
  WiFi.begin(s_ssid, s_pass);
  s_nextWifiAttempt = millis() + 1000;

  s_ctlQ = xQueueCreate(8, sizeof(Msg));
  g_uiState = UiState::Wifi;

  Serial.printf("[net] ssid=\"%s\" server=%s:%u\n", s_ssid, s_host,
                (unsigned)s_port);
}

void startTask() {
  xTaskCreate(netTask, "net", CFG_TASK_STACK_NET, nullptr, CFG_PRIO_NET,
              nullptr);
}

void send(Msg m) {
  if (s_ctlQ) xQueueSend(s_ctlQ, &m, 0);
}

bool setWifi(const char *ssid, const char *pass) {
  if (ssid == nullptr || ssid[0] == '\0') return false;
  strlcpy(s_ssid, ssid, sizeof(s_ssid));
  strlcpy(s_pass, pass ? pass : "", sizeof(s_pass));
  return true;
}

bool setServer(const char *host, uint16_t port) {
  if (host == nullptr || host[0] == '\0' || port == 0) return false;
  strlcpy(s_host, host, sizeof(s_host));
  s_port = port;
  return true;
}

void saveConfig() {
  s_prefs.begin(CFG_NVS_NAMESPACE, false);
  s_prefs.putString("ssid", s_ssid);
  s_prefs.putString("pass", s_pass);
  s_prefs.putString("host", s_host);
  s_prefs.putUShort("port", s_port);
  s_prefs.end();
  Serial.println("[net] configuration saved to NVS");
}

void printConfig() {
  Serial.printf("  ssid   : %s\n", s_ssid);
  Serial.printf("  pass   : %s\n", s_pass[0] ? "(set)" : "(empty)");
  Serial.printf("  server : %s:%u%s\n", s_host, s_port, CFG_WS_PATH);
}

const char *ssid()       { return s_ssid; }
const char *serverHost() { return s_host; }
uint16_t    serverPort() { return s_port; }

}  // namespace net
