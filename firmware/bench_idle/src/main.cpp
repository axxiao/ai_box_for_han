/*
 * Bench idle - silence the audio path and do nothing else.
 *
 * Flashed after the tone test so the 8002A is not driven while the board sits
 * on the bench. GPIO20 is held LOW: that is a flat 0 V into the RC filter, so
 * the amplifier sees 0 V after the DC block. Silent, and no carrier to hear.
 *
 * The tone test itself is untouched in firmware/tone_test - reflash that when
 * you want the beep back.
 */

#include <Arduino.h>

#define PIN_AUDIO 20

void setup() {
  Serial.begin(115200);
  delay(1500);

  pinMode(PIN_AUDIO, OUTPUT);
  digitalWrite(PIN_AUDIO, LOW);       /* 0 V -> silent */

  Serial.println();
  Serial.println("bench idle - GPIO20 held LOW, audio path silent");
}

void loop() {
  delay(1000);
}
