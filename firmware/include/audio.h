/*
 * audio.h — microphone capture (I2S) and speaker output (sigma-delta).
 */
#pragma once

#include "app.h"

namespace audio {

/* Bring up the I2S RX channel (INMP441) and the SDM output channel plus its
 * 16 kHz gptimer.  Creates g_capQ / g_playQ.  Returns false on hard failure. */
bool begin();

/* Start the capture task and the playback-pump task. */
void startTasks();

/* --- playback control (safe to call from the main loop) -------------- */
void   playbackFlush();          /* drop everything queued / in the ring   */
size_t playbackBuffered();       /* samples still waiting to be played     */
void   setVolume(uint8_t percent);

/* Synthesise and queue a short tone locally, with no server round trip.  Used
 * for the playful "hm?" acknowledgement when the child taps the mouth. */
void   playLocalTone(uint16_t freqHz, uint16_t ms);

/* --- capture info ---------------------------------------------------- */
uint32_t micRms();               /* last frame RMS, for the local VAD gate */

}  // namespace audio
