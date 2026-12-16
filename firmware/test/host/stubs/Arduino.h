
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <string>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

using String = std::string;
typedef uint8_t byte;

#define HIGH 0x1
#define LOW  0x0
#define OUTPUT 0x03
#define INPUT 0x01
#define INPUT_PULLUP 0x05
#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif
#ifndef max
#define max(a,b) ((a)>(b)?(a):(b))
#endif
#ifndef min
#define min(a,b) ((a)<(b)?(a):(b))
#endif
#define PI 3.14159265358979323846f
#define ESP_ARDUINO_VERSION_MAJOR 3

size_t strlcpy(char* dst, const char* src, size_t size);

class HardwareSerial {
public:
  void begin(unsigned long);
  int  available();
  int  read();
  void println(const char* = "");
  void println(const String&);
  void print(const char*);
  void printf(const char*, ...);
};
extern HardwareSerial Serial;

unsigned long millis();
unsigned long micros();
void delay(unsigned long);
void delayMicroseconds(unsigned int);
void pinMode(uint8_t, uint8_t);
int  digitalRead(uint8_t);
void digitalWrite(uint8_t, uint8_t);

bool ledcAttach(uint8_t pin, uint32_t freq, uint8_t resolution);
bool ledcWrite(uint8_t pin, uint32_t duty);

/* Must match the real Arduino header exactly: the enum is ADC_0db / ADC_2_5db
 * / ADC_6db / ADC_11db.  An earlier version of this stub invented the ESP-IDF
 * spelling (ADC_ATTEN_DB_12), which let the host syntax check pass while the
 * real build failed.  The whole value of a stub is being faithful. */
typedef enum { ADC_0db=0, ADC_2_5db=1, ADC_6db=2, ADC_11db=3, ADC_ATTENDB_MAX } adc_attenuation_t;
void analogSetAttenuation(adc_attenuation_t);
uint32_t analogReadMilliVolts(uint8_t pin);

class EspClass {
public:
  void restart();
  uint32_t getFreeHeap();
};
extern EspClass ESP;
