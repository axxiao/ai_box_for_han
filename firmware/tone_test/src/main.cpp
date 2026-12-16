/*
 * Simple short tone for the 8002A audio path.
 *
 *   GPIO20 --[ R1 1k ]--+--[ C1 10nF ]-- GND
 *                       |
 *                       +--[ C2 100nF ]--+-- 8002A IN+ --> speaker
 *
 * The C3 has no DAC, so the real firmware synthesises audio with the
 * sigma-delta modulator. For a wiring check that is overkill: a plain LEDC
 * square wave at the tone frequency is enough, because the RC filter passes
 * the fundamental and the 8002A amplifies it.
 *
 * Two things to know if you hear nothing:
 *   - The 8002A has a SHUTDOWN pin that the wiring table does not connect.
 *     If your module exposes it and it is floating, the amp may be held off.
 *   - The output is BTL. Neither speaker terminal is ground.
 */

#include <Arduino.h>

#define PIN_AUDIO  20
#define LEDC_CH    0
#define LEDC_BITS  8

#define TONE_HZ    1000        /* 1 kHz - small 28 mm drivers reproduce this well */
#define TONE_MS    400
#define GAP_MS     1400

void setup() {
  Serial.begin(115200);
  delay(2000);

  Serial.println();
  Serial.println("=========================================");
  Serial.println(" 8002A audio path test");
  Serial.println("=========================================");
  Serial.printf(" GPIO%d, %d Hz square wave, %d ms on / %d ms off\n",
                PIN_AUDIO, TONE_HZ, TONE_MS, GAP_MS);

  double actual = ledcSetup(LEDC_CH, TONE_HZ, LEDC_BITS);
  ledcAttachPin(PIN_AUDIO, LEDC_CH);
  ledcWrite(LEDC_CH, 0);                     /* 0% duty = silent at rest */

  Serial.printf(" ledcSetup -> %.2f Hz (asked for %d)\n", actual, TONE_HZ);
  if (actual <= 0.0) {
    Serial.println(" LEDC setup FAILED - halting");
    while (true) delay(1000);
  }
  Serial.println(" beeping...");
}

void loop() {
  ledcWrite(LEDC_CH, 128);                   /* 50% duty = square wave */
  delay(TONE_MS);
  ledcWrite(LEDC_CH, 0);                     /* silent */
  delay(GAP_MS);
  Serial.println("beep");
}
