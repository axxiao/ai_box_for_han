/*
 * audio.cpp — INMP441 capture and 8002A playback.
 *
 * CAPTURE
 *   The ESP32-C3 I2S peripheral runs in standard (Philips) mode, master, mono,
 *   32-bit slots at 16 kHz.  The INMP441 has L/R tied to GND so it drives the
 *   *left* slot and tri-states the right one; we therefore force
 *   slot_mask = I2S_STD_SLOT_LEFT (the C3 default macro selects BOTH).  The
 *   mic emits 24-bit two's-complement data, left-justified in the 32-bit slot,
 *   so the 16-bit PCM we ship is simply (raw32 >> 16).
 *
 * PLAYBACK
 *   The C3 has no DAC.  We generate the analogue waveform with the 2nd-order
 *   sigma-delta modulator: GPIO20 emits a 1-bit PDM stream whose density is
 *   the sample value (int8, -128..127 -> Vout = VDD/256*density + VDD/2).  The
 *   external 1k/10nF RC (fc ~15.9 kHz) averages it back to audio.
 *
 *   SDM has no DMA and the density must be updated once per audio sample.
 *   Updating it from a busy-waiting task would monopolise the single core for
 *   the whole duration of playback, starving the WebSocket and the display, so
 *   instead a gptimer fires at exactly 16 kHz and its ISR pops the next sample
 *   from a lock-free SPSC ring buffer.  sdm_channel_set_pulse_density() is
 *   documented as ISR-safe.
 *
 *   A small "audio" task only refills the ring from g_playQ and blocks (yields)
 *   between frames, which keeps the task watchdog happy.
 */
#include "audio.h"

#include <math.h>
#include <string.h>

#include "driver/gptimer.h"
#include "driver/i2s_std.h"
#include "driver/sdm.h"
#include "esp_err.h"

namespace audio {

/* ------------------------------------------------------------------ *
 *  Capture state                                                      *
 * ------------------------------------------------------------------ */
static i2s_chan_handle_t s_rx = nullptr;
static volatile uint32_t s_micRms = 0;

/* ------------------------------------------------------------------ *
 *  Playback state                                                     *
 * ------------------------------------------------------------------ */
static sdm_channel_handle_t s_sdm = nullptr;

/* Samples of silence after which the carrier is parked at a constant level.
 * 640 = 40 ms at 16 kHz. */
#define SDM_IDLE_PARK_SAMPLES 640u
static volatile uint16_t s_idleSamples = 0;
static gptimer_handle_t     s_timer = nullptr;

static const size_t RING_MASK = CFG_PLAY_RING_SAMPLES - 1;   /* power of 2 */

static int16_t           s_ring[CFG_PLAY_RING_SAMPLES];
static volatile uint32_t s_ringHead = 0;   /* written by the audio task */
static volatile uint32_t s_ringTail = 0;   /* written by the gptimer ISR */
static portMUX_TYPE      s_ringMux = portMUX_INITIALIZER_UNLOCKED;

static volatile uint16_t s_volumeQ8 = CFG_OUT_VOLUME_Q8;

/* ------------------------------------------------------------------ *
 *  gptimer ISR — 16 kHz sample clock                                  *
 * ------------------------------------------------------------------ */
static bool IRAM_ATTR onSampleTick(gptimer_handle_t,
                                   const gptimer_alarm_event_data_t *,
                                   void *) {
  int16_t v = 0;
  if (s_ringTail != s_ringHead) {
    v = s_ring[s_ringTail];
    s_ringTail = (s_ringTail + 1) & RING_MASK;
    s_idleSamples = 0;
    sdm_channel_set_pulse_density(s_sdm, (int8_t)(v >> 8));
    return false;
  }

  /* Nothing queued. Density 0 is a 50 % duty cycle, which leaves the 62.5 kHz
   * carrier running straight into the 8002A - audible as a constant hiss even
   * with no audio playing. After ~40 ms of silence, park the output at a
   * constant level instead: no switching, so no carrier noise. Short underruns
   * *inside* an utterance keep the carrier, so a dropped frame does not click. */
  if (s_idleSamples < SDM_IDLE_PARK_SAMPLES) {
    s_idleSamples++;
    sdm_channel_set_pulse_density(s_sdm, 0);        /* 50 %, mid-rail     */
  } else {
    sdm_channel_set_pulse_density(s_sdm, INT8_MIN); /* constant low       */
  }
  return false;
}

/* ------------------------------------------------------------------ *
 *  Ring helpers (SPSC: task produces, ISR consumes)                   *
 * ------------------------------------------------------------------ */
static inline size_t ringUsed() {
  return (size_t)((s_ringHead - s_ringTail) & RING_MASK);
}

static inline size_t ringFree() { return RING_MASK - ringUsed(); }

static void ringPush(const int16_t *src, size_t n) {
  uint32_t h = s_ringHead;
  for (size_t i = 0; i < n; i++) {
    s_ring[h] = src[i];
    h = (h + 1) & RING_MASK;
  }
  s_ringHead = h;   /* publish only after the samples are visible */
}

/* ------------------------------------------------------------------ *
 *  Capture task                                                       *
 * ------------------------------------------------------------------ */
static void micTask(void *) {
  static int32_t raw[CFG_FRAME_SAMPLES];
  AudioFrame frame;

  for (;;) {
    size_t got = 0;
    esp_err_t err = i2s_channel_read(s_rx, raw, sizeof(raw), &got,
                                     pdMS_TO_TICKS(100));
    if (err != ESP_OK || got < sizeof(raw)) {
      vTaskDelay(pdMS_TO_TICKS(5));      /* yield; never spin here */
      continue;
    }

    /* 24-bit sample left-justified in 32 bits -> top 16 bits. */
    uint64_t acc = 0;
    for (int i = 0; i < CFG_FRAME_SAMPLES; i++) {
      int16_t s = (int16_t)(raw[i] >> 16);
      frame.pcm[i] = s;
      acc += (uint32_t)((int32_t)s * (int32_t)s);
    }
    s_micRms = (uint32_t)sqrtf((float)acc / (float)CFG_FRAME_SAMPLES);

    /* Only forward while the talk gate is open.  We keep reading even when
     * closed so the DMA stream stays fresh (no stale burst on button-down). */
    if (g_captureActive) {
      if (xQueueSend(g_capQ, &frame, 0) != pdTRUE) {
        /* Queue full: the network is the bottleneck.  Drop the frame rather
         * than block the mic (the server's VAD tolerates a gap). */
      }
    }
  }
}

/* ------------------------------------------------------------------ *
 *  Playback pump task                                                 *
 * ------------------------------------------------------------------ */
static void audioTask(void *) {
  static int16_t scratch[CFG_FRAME_SAMPLES];
  AudioFrame frame;

  for (;;) {
    if (xQueueReceive(g_playQ, &frame, pdMS_TO_TICKS(100)) != pdTRUE) {
      continue;                      /* yield; keeps the WDT happy */
    }

    /* Volume in Q8, saturating to int16. */
    const int32_t vol = s_volumeQ8;
    for (int i = 0; i < CFG_FRAME_SAMPLES; i++) {
      int32_t v = ((int32_t)frame.pcm[i] * vol) >> 8;
      if (v > 32767) v = 32767;
      if (v < -32768) v = -32768;
      scratch[i] = (int16_t)v;
    }

    /* Feed the ring, blocking (and yielding) if it is full. */
    size_t off = 0;
    while (off < CFG_FRAME_SAMPLES) {
      size_t space = ringFree();
      if (space == 0) {
        vTaskDelay(1);
        continue;
      }
      size_t chunk = CFG_FRAME_SAMPLES - off;
      if (chunk > space) chunk = space;
      ringPush(scratch + off, chunk);
      off += chunk;
    }
  }
}

/* ------------------------------------------------------------------ *
 *  Init                                                               *
 * ------------------------------------------------------------------ */
static bool initCapture() {
  i2s_chan_config_t chan_cfg =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.auto_clear = true;
  if (i2s_new_channel(&chan_cfg, nullptr, &s_rx) != ESP_OK) return false;

  i2s_std_config_t std_cfg = {};
  std_cfg.clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(CFG_SAMPLE_RATE);
  std_cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
      I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO);
  std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;   /* INMP441 L/R = GND */
  std_cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  std_cfg.gpio_cfg.bclk = (gpio_num_t)CFG_PIN_I2S_BCLK;
  std_cfg.gpio_cfg.ws   = (gpio_num_t)CFG_PIN_I2S_WS;
  std_cfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
  std_cfg.gpio_cfg.din  = (gpio_num_t)CFG_PIN_I2S_DIN;
  std_cfg.gpio_cfg.invert_flags.mclk_inv = false;
  std_cfg.gpio_cfg.invert_flags.bclk_inv = false;
  std_cfg.gpio_cfg.invert_flags.ws_inv   = false;

  if (i2s_channel_init_std_mode(s_rx, &std_cfg) != ESP_OK) return false;
  if (i2s_channel_enable(s_rx) != ESP_OK) return false;
  return true;
}

static bool initPlayback() {
  /* --- sigma-delta output ------------------------------------------ */
  sdm_config_t sdm_cfg = {};
  sdm_cfg.gpio_num       = CFG_PIN_SDM_AUDIO;
  sdm_cfg.clk_src        = SDM_CLK_SRC_DEFAULT;
  sdm_cfg.sample_rate_hz = CFG_SDM_CARRIER_HZ;
  sdm_cfg.flags.invert_out   = 0;
  sdm_cfg.flags.io_loop_back = 0;
  if (sdm_new_channel(&sdm_cfg, &s_sdm) != ESP_OK) return false;
  if (sdm_channel_enable(s_sdm) != ESP_OK) return false;

  /* --- 16 kHz sample clock ----------------------------------------- */
  gptimer_config_t tcfg = {};
  tcfg.clk_src       = GPTIMER_CLK_SRC_DEFAULT;
  tcfg.direction     = GPTIMER_COUNT_UP;
  tcfg.resolution_hz = 16000000;          /* 62.5 ns per tick            */
  if (gptimer_new_timer(&tcfg, &s_timer) != ESP_OK) return false;

  gptimer_event_callbacks_t cbs = {};
  cbs.on_alarm = onSampleTick;
  if (gptimer_register_event_callbacks(s_timer, &cbs, nullptr) != ESP_OK)
    return false;

  gptimer_alarm_config_t acfg = {};
  acfg.alarm_count                = 16000000 / CFG_SAMPLE_RATE;  /* 1000  */
  acfg.reload_count               = 0;
  acfg.flags.auto_reload_on_alarm = true;
  if (gptimer_set_alarm_action(s_timer, &acfg) != ESP_OK) return false;

  if (gptimer_enable(s_timer) != ESP_OK) return false;
  if (gptimer_start(s_timer) != ESP_OK) return false;
  return true;
}

bool begin() {
  g_capQ  = xQueueCreate(CFG_CAP_QUEUE_LEN, sizeof(AudioFrame));
  g_playQ = xQueueCreate(CFG_PLAY_QUEUE_LEN, sizeof(AudioFrame));
  if (g_capQ == nullptr || g_playQ == nullptr) return false;

  if (!initCapture())  return false;
  if (!initPlayback()) return false;
  return true;
}

void startTasks() {
  xTaskCreate(micTask,   "mic", CFG_TASK_STACK_MIC,   nullptr, CFG_PRIO_MIC,
              nullptr);
  xTaskCreate(audioTask, "spk", CFG_TASK_STACK_AUDIO, nullptr, CFG_PRIO_AUDIO,
              nullptr);
}

void playbackFlush() {
  xQueueReset(g_playQ);
  /* Interrupts are masked inside the critical section, so the ISR cannot race
   * the index reset; the modulator is silenced within one sample period. */
  portENTER_CRITICAL(&s_ringMux);
  s_ringTail = s_ringHead;
  portEXIT_CRITICAL(&s_ringMux);
}

size_t playbackBuffered() { return ringUsed(); }

void setVolume(uint8_t percent) {
  if (percent > 100) percent = 100;
  s_volumeQ8 = (uint16_t)((256u * percent) / 100u);
}

void playLocalTone(uint16_t freqHz, uint16_t ms) {
  if (g_playQ == nullptr) return;
  /* A gentle two-note "hm?" — a sine with a short attack/release envelope so
   * it does not click.  We push whole AudioFrames into g_playQ, exactly as if
   * the server had sent them, so the SDM path is reused unchanged.  Amplitude
   * is kept well below full scale to leave headroom for the volume scaling. */
  const int total = (CFG_SAMPLE_RATE * ms) / 1000;
  const int amp   = 9000;
  float phase = 0.0f;
  AudioFrame f;
  int produced = 0;
  int framePos = 0;
  for (int n = 0; n < total; n++) {
    /* Pitch droops slightly across the sound (a question mark). */
    const float t = (float)n / (float)total;
    const float f0 = freqHz * (1.0f - 0.18f * t);
    phase += 6.2831853f * f0 / CFG_SAMPLE_RATE;
    if (phase > 6.2831853f) phase -= 6.2831853f;

    /* 10 ms attack, 60 ms release. */
    float env = 1.0f;
    const int attack  = CFG_SAMPLE_RATE / 100;
    const int release = (CFG_SAMPLE_RATE * 60) / 1000;
    if (n < attack) env = (float)n / attack;
    else if (n > total - release) env = (float)(total - n) / release;

    f.pcm[framePos++] = (int16_t)(sinf(phase) * amp * env);
    if (framePos == CFG_FRAME_SAMPLES) {
      xQueueSend(g_playQ, &f, 0);   /* drop if full — never block the UI */
      framePos = 0;
      produced++;
    }
  }
  if (framePos > 0) {
    for (int i = framePos; i < CFG_FRAME_SAMPLES; i++) f.pcm[i] = 0;
    xQueueSend(g_playQ, &f, 0);
  }
  (void)produced;
}

uint32_t micRms() { return s_micRms; }

}  // namespace audio
