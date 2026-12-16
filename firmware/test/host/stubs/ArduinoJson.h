
#pragma once
#include "Arduino.h"
class DeserializationError {
public:
  operator bool() const;
};
class JsonVariant {
public:
  operator const char*() const;
  template <typename T> T operator|(const T& def) const { return def; }
};
template <size_t N>
class StaticJsonDocument {
public:
  JsonVariant operator[](const char*) const;
};
DeserializationError deserializeJson(const StaticJsonDocument<1024>&, const char*, size_t);
