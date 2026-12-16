/*
 * Speak "Hello, I am Tuobi" through the 8002A audio path.
 *
 *   GPIO20 --[ 1k + 10nF ]--[ 100nF ]-- 8002A IN+ --> speaker
 *
 * The C3 has no DAC, so audio is made with PWM: the LEDC runs a fast carrier
 * (62.5 kHz, well above the RC filter's 15.9 kHz corner so the filter removes
 * it) and a hardware timer steps the duty cycle through the sample array at
 * exactly the sample rate. The RC filter averages the carrier back into the
 * waveform, and the 8002A amplifies it.
 *
 * The samples in voice_pcm.h are 8-bit unsigned, which matches the LEDC's
 * 8-bit duty resolution one-for-one - no scaling needed in the ISR.
 *
 * Note: this is PWM, not the sigma-delta modulator the final firmware will use.
 * SDM needs ESP-IDF 5.x (driver/sdm.h) which the stock espressif32 platform
 * does not have; PWM is the equivalent trick and needs nothing extra.
 */

#include <Arduino.h>

#include "voice_pcm.h"

#define PIN_AUDIO  20
#define LEDC_CH    0
#define LEDC_BITS  8
#define CARRIER_HZ 62500        /* max for 8-bit is 312.5 kHz; higher = easier to filter */

#define TIMER_DIV  40           /* 80 MHz APB / 40 = 2 MHz tick */
#define TIMER_TICKS (2000000UL / VOICE_PCM_RATE)

#define REPEATS    5            /* play a few times, then go quiet */

static volatile uint32_t s_idx     = 0;
static volatile bool     s_playing = false;
static hw_timer_t       *s_timer   = nullptr;

void IRAM_ATTR onSample() {
  if (!s_playing) return;
  if (s_idx >= VOICE_PCM_LEN) {
    s_playing = false;
    ledcWrite(LEDC_CH, 0);              /* silent between plays */
    return;
  }
  ledcWrite(LEDC_CH, VOICE_PCM[s_idx++]);
}

void setup() {
  Serial.begin(115200);
  delay(1500);

  Serial.println();
  Serial.println("=========================================");
  Serial.println(" voice playback test");
  Serial.println("=========================================");
  Serial.printf(" \"Hello, I am Tuobi.\"\n");
  Serial.printf(" %lu samples @ %lu Hz = %.2f s, %d repeats\n",
                (unsigned long)VOICE_PCM_LEN, (unsigned long)VOICE_PCM_RATE,
                (double)VOICE_PCM_LEN / VOICE_PCM_RATE, REPEATS);
  Serial.printf(" GPIO%d, %d Hz carrier, %d-bit PWM\n",
                PIN_AUDIO, CARRIER_HZ, LEDC_BITS);

  double actual = ledcSetup(LEDC_CH, CARRIER_HZ, LEDC_BITS);
  ledcAttachPin(PIN_AUDIO, LEDC_CH);
  ledcWrite(LEDC_CH, 0);

  Serial.printf(" ledcSetup -> %.0f Hz carrier\n", actual);
  if (actual <= 0.0) {
    Serial.println(" LEDC setup FAILED - halting");
    while (true) delay(1000);
  }

  s_timer = timerBegin(0, TIMER_DIV, true);
  timerAttachInterrupt(s_timer, &onSample, true);
  timerAlarmWrite(s_timer, TIMER_TICKS, true);
  timerAlarmEnable(s_timer);

  Serial.printf(" sample timer: %lu ticks @ 2 MHz = %lu Hz\n",
                (unsigned long)TIMER_TICKS, (unsigned long)(2000000UL / TIMER_TICKS));
  Serial.println(" speaking...");
}

void loop() {
  static int done = 0;

  if (!s_playing) {
    if (done >= REPEATS) {
      delay(1000);
      return;
    }
    delay(2000);
    s_idx = 0;
    s_playing = true;
    done++;
    Serial.printf(" play %d/%d\n", done, REPEATS);
  }
  delay(20);
}
