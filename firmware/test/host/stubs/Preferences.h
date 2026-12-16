
#pragma once
#include "Arduino.h"
class Preferences {
public:
  bool begin(const char*, bool);
  void end();
  bool isKey(const char*);
  String getString(const char*, const String&);
  unsigned short getUShort(const char*, unsigned short);
  unsigned long  getULong(const char*, unsigned long);
  bool getBool(const char*, bool);
  size_t putString(const char*, const String&);
  size_t putUShort(const char*, unsigned short);
  size_t putULong(const char*, unsigned long);
  size_t putBool(const char*, bool);
};
