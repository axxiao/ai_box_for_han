/*
 * INMP441 microphone test for the ESP32-C3 Super Mini.
 *
 * Reads I2S samples and prints per-channel RMS and peak levels so you can tell
 * a working mic from a silent one, and left from right.
 *
 *   BCLK (SCK) -> GPIO2
 *   WS   (LRCL) -> GPIO8
 *   SD   (data) -> GPIO10
 *   L/R          -> GND (left) or 3V3 (right) -- both are reported, see below
 *
 * The INMP441 puts 24 bits of data left-justified in a 32-bit slot, so samples
 * are shifted right by 8 to land on the real 24-bit value.
 *
 * Both channels are captured and reported separately rather than assuming one.
 * With ONLY_LEFT a mic whose L/R pin is tied high reads as pure silence, which
 * looks exactly like a broken mic -- reporting both removes that trap.
 */

#include <Arduino.h>
#include <driver/i2s.h>

#define PIN_I2S_BCLK 2
#define PIN_I2S_WS   8
#define PIN_I2S_SD   10

#define I2S_PORT     I2S_NUM_0
#define SAMPLE_RATE  16000
#define FRAMES       256          /* stereo frames per read */

static void report(const char *tag, esp_err_t e) {
  Serial.printf("  %-22s %s (%d)\n", tag, e == ESP_OK ? "OK" : "FAILED", (int)e);
}

void setup() {
  Serial.begin(115200);
  delay(2500);                    /* let the USB CDC come up */

  Serial.println();
  Serial.println("================================================");
  Serial.println(" ESP32-C3  INMP441 microphone test");
  Serial.println("================================================");
  Serial.printf(" BCLK=GPIO%d  WS=GPIO%d  SD=GPIO%d  @ %d Hz\n",
                PIN_I2S_BCLK, PIN_I2S_WS, PIN_I2S_SD, SAMPLE_RATE);
  Serial.println();

  i2s_config_t cfg = {};
  cfg.mode                 = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
  cfg.sample_rate          = SAMPLE_RATE;
  cfg.bits_per_sample      = I2S_BITS_PER_SAMPLE_32BIT;
  cfg.channel_format       = I2S_CHANNEL_FMT_RIGHT_LEFT;   /* capture both */
  cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  cfg.intr_alloc_flags     = ESP_INTR_FLAG_LEVEL1;
  cfg.dma_buf_count        = 4;
  cfg.dma_buf_len          = FRAMES * 2;
  cfg.use_apll             = false;
  cfg.tx_desc_auto_clear   = false;
  cfg.fixed_mclk           = 0;

  i2s_pin_config_t pins = {};
  pins.bck_io_num   = PIN_I2S_BCLK;
  pins.ws_io_num    = PIN_I2S_WS;
  pins.data_out_num = I2S_PIN_NO_CHANGE;
  pins.data_in_num  = PIN_I2S_SD;

  /* --- tri-state probe on every mic line ------------------------------
     Distinguishes "nothing is connected to this pin" from "something is
     actively driving it". A floating pin follows the internal pull; a pin
     with a real driver on it does not.

     All three mic signals are probed, not just SD: if the data line got
     landed on a strapping pin by mistake, that pin reads as DRIVEN while
     GPIO10 stays floating -- which pinpoints the miswire. */
  /* GPIO0, GPIO1 and GPIO21 are unconnected in this build, so they act as
     CONTROLS: they show what "nothing attached" looks like on this chip.
     Without them the strapping pins cannot be read -- the ROM leaves
     internal pulls on GPIO2/8/9 and they can look "driven" when they are
     in fact bare. Compare each mic pin against the controls. */
  const int   probe_pins[]  = { 0, 1, 21, PIN_I2S_BCLK, PIN_I2S_WS, 9, PIN_I2S_SD };
  const char *probe_names[] = { "ctrl0", "ctrl1", "ctrl21", "BCLK", "WS", "BOOT", "SD" };

  Serial.println("Pin probe (pull-up, then pull-down; following both = floating):");
  for (size_t i = 0; i < sizeof(probe_pins) / sizeof(probe_pins[0]); i++) {
    int p = probe_pins[i];
    pinMode(p, INPUT_PULLUP);
    delay(5);
    int pu = digitalRead(p);
    pinMode(p, INPUT_PULLDOWN);
    delay(5);
    int pd = digitalRead(p);
    pinMode(p, INPUT);

    const char *v;
    if (pu == 1 && pd == 0)      v = "FLOATING - nothing driving it";
    else if (pu == 0 && pd == 0) v = "DRIVEN LOW";
    else if (pu == 1 && pd == 1) v = "DRIVEN HIGH";
    else                         v = "indeterminate";
    Serial.printf("  %-5s GPIO%-3d  up=%d down=%d  -> %s\n",
                  probe_names[i], p, pu, pd, v);
  }
  Serial.println();

  Serial.println("I2S init:");
  esp_err_t e1 = i2s_driver_install(I2S_PORT, &cfg, 0, NULL);
  report("i2s_driver_install", e1);
  esp_err_t e2 = i2s_set_pin(I2S_PORT, &pins);
  report("i2s_set_pin", e2);
  i2s_zero_dma_buffer(I2S_PORT);

  if (e1 != ESP_OK || e2 != ESP_OK) {
    Serial.println();
    Serial.println("I2S did not start - nothing to measure. Halting.");
    while (true) delay(1000);
  }

  Serial.println();
  Serial.println(" Streaming. Clap, talk, or tap the mic.");
  Serial.println(" rms ~0 on both channels = silent or miswired.");
  Serial.println("------------------------------------------------");
}

void loop() {
  static int32_t buf[FRAMES * 2];
  size_t got = 0;

  esp_err_t e = i2s_read(I2S_PORT, buf, sizeof(buf), &got, portMAX_DELAY);
  int frames = got / (sizeof(int32_t) * 2);
  if (frames <= 0) {
    Serial.printf("i2s_read returned nothing (err %d)\n", (int)e);
    delay(300);
    return;
  }

  int64_t sumL = 0, sumR = 0;
  int32_t peakL = 0, peakR = 0;
  int32_t rawPeakL = 0, rawPeakR = 0;
  uint32_t orBits = 0;                   /* OR of every raw word */

  for (int i = 0; i < frames; i++) {
    int32_t rawL = buf[i * 2];
    int32_t rawR = buf[i * 2 + 1];
    orBits |= (uint32_t)rawL | (uint32_t)rawR;
    if (abs(rawL) > rawPeakL) rawPeakL = abs(rawL);
    if (abs(rawR) > rawPeakR) rawPeakR = abs(rawR);

    int32_t l = rawL >> 8;                /* 24-bit data in a 32-bit slot */
    int32_t r = rawR >> 8;
    sumL += (int64_t)l * l;
    sumR += (int64_t)r * r;
    if (abs(l) > peakL) peakL = abs(l);
    if (abs(r) > peakR) peakR = abs(r);
  }

  double rmsL = sqrt((double)sumL / frames);
  double rmsR = sqrt((double)sumR / frames);

  /* OR of every raw bit: 0x00000000 means the data line is genuinely idle,
     not that the >>8 shift threw away a real signal. */
  Serial.printf("L rms=%8.1f pk=%7d | R rms=%8.1f pk=%7d | raw pk L=%9d R=%9d | OR=0x%08X\n",
                rmsL, (int)peakL, rmsR, (int)peakR,
                (int)rawPeakL, (int)rawPeakR, (unsigned)orBits);
  delay(200);
}
