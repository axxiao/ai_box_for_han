/*
 * app.h — shared application state and cross-module interfaces.
 *
 * The firmware is split into small modules that own their own hardware:
 *
 *   display.*   ST7789V2 panel + the animated face (banded sprite renderer)
 *   audio.*     INMP441 capture (I2S) and SDM playback (gptimer-driven)
 *   net.*       Wi-Fi (reconnect w/ backoff) + WebSocket client + NVS config
 *   sensors.*   CST816S touch polling + battery ADC
 *   main.cpp    boot, the push-to-talk state machine and the serial console
 *
 * Everything shared between tasks lives here.  Because this is a single-core
 * MCU, only a handful of values are shared and all of them are either plain
 * scalars marked `volatile` or guarded by a short critical section.
 */
#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

#include "config.h"
#include "gesture.h"

/* ------------------------------------------------------------------ *
 *  Audio frame — the unit of exchange with the server                  *
 * ------------------------------------------------------------------ */
struct AudioFrame {
  int16_t pcm[CFG_FRAME_SAMPLES];
};

/* ------------------------------------------------------------------ *
 *  Globals owned by main.cpp                                          *
 * ------------------------------------------------------------------ */
extern volatile UiState g_uiState;      /* what the face is showing      */
extern volatile bool    g_captureActive;/* mic frames are forwarded      */
extern volatile float   g_playLevel;    /* 0..1 playback amplitude       */
extern volatile bool    g_buttonDown;   /* push-to-talk / touch is held  */
extern volatile bool    g_wifiUp;       /* STA got an IP address         */
extern volatile bool    g_wsUp;         /* WebSocket handshake complete  */
extern volatile bool    g_answerFinal;  /* last "text" message was final */

extern QueueHandle_t    g_capQ;         /* AudioFrame -> net task (TX)   */
extern QueueHandle_t    g_playQ;        /* AudioFrame -> audio task (RX) */

extern portMUX_TYPE     g_textMux;      /* guards g_answerText           */
extern char             g_answerText[CFG_ANSWER_TEXT_LEN];

/* Copy the answer string under the text spinlock (producer: net task,
 * consumer: display).  Always NUL-terminates. */
void appSetAnswerText(const char *s);
void appGetAnswerText(char *out, size_t n);

/* Battery voltage in millivolts, updated by sensors.cpp. */
extern volatile uint32_t g_vbatMv;
