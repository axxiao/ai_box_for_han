/*
 * HOST STUB — stand-in for the ESP32 Arduino core's DNSServer.h (captive
 * portal DNS hijack).  Signatures mirror the core class; behaviour empty.
 */
#pragma once
#include "Arduino.h"
#include "WiFi.h"

class DNSServer {
public:
  bool start(uint16_t port, const String& domain, const IPAddress& ip);
  void processNextRequest();
  void stop();
};
