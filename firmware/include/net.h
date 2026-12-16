/*
 * net.h — Wi-Fi management, WebSocket client and persisted configuration.
 *
 * All WebSocket traffic (both directions) happens on a single FreeRTOS task,
 * because arduinoWebSockets is not thread-safe.  Other modules post control
 * messages through net::send().
 */
#pragma once

#include <stdint.h>

#include "app.h"

namespace net {

enum class Msg : uint8_t {
  SpeechStart,   /* {"type":"speech_start"} */
  SpeechEnd,     /* {"type":"speech_end"}   */
  BargeIn,       /* {"type":"barge_in"}     */
  Cancel,        /* {"type":"cancel"}       */
  Repeat,        /* {"type":"repeat"}       */
};

/* Load persisted config, bring up Wi-Fi and (once associated) the WebSocket
 * client.  Must be called before startTask(). */
void begin();

/* Spawn the network task. */
void startTask();

/* Queue a control message for the network task (thread-safe). */
void send(Msg m);

/* --- configuration (persisted in NVS) -------------------------------- */
bool setWifi(const char *ssid, const char *pass);
bool setServer(const char *host, uint16_t port);
void saveConfig();
void printConfig();

const char *ssid();
const char *serverHost();
uint16_t    serverPort();

}  // namespace net
