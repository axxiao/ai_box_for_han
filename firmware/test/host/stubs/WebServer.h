/*
 * HOST STUB — stand-in for the ESP32 Arduino core's WebServer.h (captive
 * portal).  Signatures mirror the core class; behaviour is empty.
 */
#pragma once
#include "Arduino.h"

#define HTTP_GET  1
#define HTTP_POST 2
#define HTTP_ANY  0

class WebServer {
public:
  WebServer(uint16_t port);
  void on(const char* uri, int method, void (*fn)());
  void onNotFound(void (*fn)());
  void begin();
  void handleClient();
  bool hasArg(const char* name);
  String arg(const char* name);
  void send(int code, const char* content_type, const String& content);
  void send(int code, const char* content_type, const char* content);
};
