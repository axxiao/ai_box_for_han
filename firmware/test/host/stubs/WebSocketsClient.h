
#pragma once
#include "Arduino.h"
typedef enum {
  WStype_ERROR, WStype_DISCONNECTED, WStype_CONNECTED, WStype_TEXT,
  WStype_BIN, WStype_PING, WStype_PONG,
  WStype_FRAGMENT_TEXT_START, WStype_FRAGMENT_BIN_START,
  WStype_FRAGMENT, WStype_FRAGMENT_FIN
} WStype_t;
class WebSocketsClient {
public:
  void begin(const char*, uint16_t, const char*);
  void onEvent(void (*)(WStype_t, uint8_t*, size_t));
  void setReconnectInterval(uint32_t);
  void enableHeartbeat(uint32_t, uint32_t, uint8_t);
  void loop();
  void disconnect();
  bool sendTXT(const char*);
  bool sendBIN(uint8_t*, size_t);
};
