
#pragma once
#include "Arduino.h"
#define WL_CONNECTED 3
#define WL_DISCONNECTED 6
#define WIFI_STA 1
#define WIFI_AP 2
#define WIFI_AP_STA 3
#define WIFI_OFF 0
class IPAddress { public: String toString() const; };
class WiFiClass {
public:
  void persistent(bool);
  bool mode(int);
  bool setSleep(bool);
  bool setAutoReconnect(bool);
  int  status();
  int  begin(const char*, const char*);
  bool disconnect();
  int8_t RSSI();
  IPAddress localIP();
  bool softAP(const char* ssid, const char* pass = nullptr);
  IPAddress softAPIP();
};
extern WiFiClass WiFi;
