/*
 * Han's AI Box — compile-time configuration
 * -----------------------------------------
 * Everything that is *fixed by the hardware* lives here, together with the
 * tunables and the factory-default network settings.  The network settings can
 * be overridden at runtime and are then persisted in NVS (see net.cpp); the
 * values below are only the fallback used on a virgin / erased device.
 *
 * This firmware is a THIN CLIENT.  It never performs speech recognition or
 * language modelling locally — it captures microphone audio, streams it to a
 * LAN server over a WebSocket, and plays back the PCM the server returns.
 */
#pragma once

#include <stdint.h>

/* ------------------------------------------------------------------ *
 *  Identity reported to the server in the {"type":"hello"} message    *
 * ------------------------------------------------------------------ */
#define CFG_DEVICE_ID        "han-box-01"
#define CFG_FW_VERSION       "0.1.0"

/* ------------------------------------------------------------------ *
 *  Pin map — DO NOT CHANGE (hard-wired on the board)                  *
 * ------------------------------------------------------------------ */
#define CFG_PIN_TP_SDA       0     /* CST816S I2C data   (4.7k pull-up)  */
#define CFG_PIN_TP_SCL       1     /* CST816S I2C clock  (4.7k pull-up)  */
#define CFG_PIN_I2S_BCLK     2     /* INMP441 SCK        (strapping)     */
#define CFG_PIN_BTN_TALK     21    /* push-to-talk, to GND, active low.
                                    * Moved off GPIO3 to free its ADC.
                                    * GPIO21 has no ADC - fine for a button */
#define CFG_PIN_LCD_CLK      4     /* ST7789V2 SPI clock                 */
#define CFG_PIN_LCD_DC       5     /* ST7789V2 data/command              */
#define CFG_PIN_LCD_DIN      6     /* ST7789V2 SPI MOSI                  */
#define CFG_PIN_LCD_CS       7     /* ST7789V2 chip select               */
#define CFG_PIN_I2S_WS       8     /* INMP441 WS/LRCK    (strapping,LED)*/
#define CFG_PIN_LCD_BL       9     /* backlight, LEDC-PWM dimmable (BOOT) */
#define CFG_PIN_I2S_DIN      10    /* INMP441 SD (mic data in)           */
#define CFG_PIN_SDM_AUDIO    20    /* sigma-delta out -> RC -> 8002A     */
/* Battery sensing: the ESP32-C3's ADC pins are ADC1 = GPIO0-4 and ADC2 =
 * GPIO5. GPIO21 has NO ADC, so the divider goes on GPIO3 = ADC1_CH3 and the
 * talk button moves to GPIO21. See docs/WIRING.md. */
#define CFG_PIN_VBAT_SENSE    3    /* ADC1_CH3, 100k/47k divider         */

/* ------------------------------------------------------------------ *
 *  Audio                                                              *
 * ------------------------------------------------------------------ */
#define CFG_SAMPLE_RATE      16000  /* Hz, mono 16-bit LE              */
#define CFG_FRAME_SAMPLES    512    /* 32 ms per WebSocket binary frame */

/* Sigma-delta carrier ("over sample rate") — the 1-bit PDM bit rate.  The
 * external RC (1k/10nF, fc ~15.9 kHz) averages this back to an analogue
 * voltage, so the carrier must sit far above the audio band.  1 MHz gives an
 * oversampling ratio of ~62 with a 2nd-order modulator: ample for speech. */
#define CFG_SDM_CARRIER_HZ   1000000UL

/* Output volume in Q8 (256 == unity).  The density byte is only 8-bit so
 * anything above unity just clips; 200 leaves a little headroom. */
#define CFG_OUT_VOLUME_Q8    200

/* ------------------------------------------------------------------ *
 *  Display                                                            *
 * ------------------------------------------------------------------ */
#define CFG_DISPLAY_W        240
#define CFG_DISPLAY_H        280
#define CFG_BAND_H           40                              /* sprite height */
#define CFG_BAND_COUNT       (CFG_DISPLAY_H / CFG_BAND_H)    /* 7 bands       */
#define CFG_SPI_HZ           40000000UL                      /* panel SPI clk */

/* ------------------------------------------------------------------ *
 *  Screen layout (see docs/TOUCH.md)                                  *
 *                                                                     *
 *  These are shared by BOTH the hit-tester in sensors.cpp and the     *
 *  renderer in display.cpp, so a touch always lands on the button it  *
 *  visually appears to.  Never duplicate these numbers.               *
 * ------------------------------------------------------------------ */
#define CFG_FACE_H           208                    /* face region height  */
#define CFG_STRIP_Y          208                    /* control strip top   */
#define CFG_STRIP_H          72                     /* control strip height*/
#define CFG_STRIP_BTN_W      80                     /* each button is 80px */
#define CFG_STRIP_CX0        44                     /* repeat  button ctr  */
#define CFG_STRIP_CX1        120                    /* talk    button ctr  */
#define CFG_STRIP_CX2        196                    /* volume  button ctr  */

/* Bottom-right 60x60 corner that opens the parent menu on a long press. */
#define CFG_MENU_ZONE_X      180
#define CFG_MENU_ZONE_Y      220
#define CFG_MENU_ZONE_W      60
#define CFG_MENU_ZONE_H      60

/* Reading mode: face shrinks to an 88px header, text fills the rest. */
#define CFG_READ_HEADER_H    88
#define CFG_READ_TEXT_Y      96
#define CFG_READ_TEXT_X      12
#define CFG_READ_TEXT_W      (CFG_DISPLAY_W - 2 * CFG_READ_TEXT_X)
#define CFG_READ_LINE_H      26                     /* font-4 line advance  */

/* Face geometry shared with the ear / mouth hit-tests.  The face must fit
 * the 208 px region ABOVE the always-visible control strip, so the head is
 * centred at y=108 with r=68 (spanning y 40..176; the original 116/76 reached
 * y=192 and collided with the status line).  Ears are the two blobs
 * at the top corners of the head; the mouth is the smile below the eyes. */
#define CFG_FACE_CX          120
#define CFG_FACE_CY          108
#define CFG_FACE_R           68
#define CFG_EAR_LX           74                     /* left  ear centre     */
#define CFG_EAR_RX           166                    /* right ear centre     */
#define CFG_EAR_Y            34
#define CFG_EAR_R            30                     /* ear hit radius       */
#define CFG_MOUTH_CX         120
#define CFG_MOUTH_CY         144
#define CFG_MOUTH_HIT_R      34                     /* mouth hit radius     */

/* ------------------------------------------------------------------ *
 *  Factory-default network settings (runtime-overridable, kept in NVS)*
 * ------------------------------------------------------------------ */
#define CFG_DEF_WIFI_SSID    "hanbox-lan"
#define CFG_DEF_WIFI_PASS    "changeme123"
#define CFG_DEF_SERVER_HOST  "192.168.1.100"
#define CFG_DEF_SERVER_PORT  8765
#define CFG_WS_PATH          "/voice"
#define CFG_NVS_NAMESPACE    "hanbox"

/* ------------------------------------------------------------------ *
 *  Behaviour tunables                                                 *
 * ------------------------------------------------------------------ */
#define CFG_TALK_TAIL_MS     300    /* keep streaming after button release */
#define CFG_VAD_OPEN_RMS     500    /* RMS that opens the local speech gate */
#define CFG_VAD_CLOSE_MS     700    /* silence before local speech_end      */
#define CFG_STATUS_PERIOD_MS 30000  /* periodic {"type":"status"}           */
#define CFG_BATT_PERIOD_MS   10000  /* battery ADC sampling period          */
#define CFG_BATT_LOW_MV      3400   /* log/report a low battery below this  */

/* Reading mode is a transient view. After this long with no input the box
 * returns to the main face, so it never sits on page 1 of an old answer. */
#define CFG_READ_IDLE_MS     60000

/* Energy saving: blank the panel after 3 minutes with no input. The backlight
 * is PWM on GPIO9, so this is a real power saving, not just a black rectangle:
 * it drops the panel's ~40-60 mA. Any touch or press brings it straight back,
 * and the ST7789 GRAM survives DISPOFF so the last image returns instantly. */
#define CFG_SCREEN_OFF_MS    180000
#define CFG_TOUCH_POLL_MS    25     /* CST816S polling period               */
#define CFG_FACE_FPS         15     /* full-screen face refresh rate        */
#define CFG_WDT_TIMEOUT_MS   10000  /* task watchdog timeout                */

/* ------------------------------------------------------------------ *
 *  Touch / gesture tunables                                           *
 * ------------------------------------------------------------------ */
/* CST816S LongPressTime (reg 0xFC) counts in 100 ms units? No — the chip's
 * LongPressTime register is in units of *seconds* on the CST816S register
 * declaration (value 2 == 2 s); the factory default of 0x0A is the 10 s the
 * datasheet warns about.  We want a 2 s hardware long press and then extend
 * the *same* hold in firmware to 3 s for the parent-menu corner. */
#define CFG_CST_LONGPRESS_S  2      /* reg 0xFC value: 2 s long press       */
#define CFG_VOL_STEP_PCT     10     /* slide = +/- 10 %                     */
#define CFG_VOL_HUD_MS       1500   /* volume HUD visible time              */
#define CFG_MENU_HOLD_MS     3000   /* hold this long in the corner         */
#define CFG_EAR_WIGGLE_MS    700    /* ear wiggle animation duration        */
#define CFG_HM_MS            450    /* "hm?" acknowledgement sound length   */

/* Settings bounds (also enforced by settings.cpp). */
#define CFG_VOL_LIMIT_MIN    20
#define CFG_VOL_LIMIT_MAX    100
#define CFG_VOL_LIMIT_DEF    70
#define CFG_BRIGHT_MIN       10
#define CFG_BRIGHT_MAX       100
#define CFG_BRIGHT_DEF       60

/* Parent-menu item count (kept in one place; the renderer and the action
 * handler must agree). */
#define CFG_MENU_ITEMS       8

/* Task priorities (FreeRTOS: higher number == higher priority).
 * On the single-core C3 the network task must out-rank the render loop so
 * that the WebSocket keeps draining while the face is being pushed. */
#define CFG_PRIO_NET         3
#define CFG_PRIO_MIC         2
#define CFG_PRIO_AUDIO       2
#define CFG_PRIO_LOOP        1

#define CFG_TASK_STACK_NET   6144
#define CFG_TASK_STACK_MIC   4096
#define CFG_TASK_STACK_AUDIO 4096

/* ------------------------------------------------------------------ *
 *  Protocol constants                                                 *
 * ------------------------------------------------------------------ */
#define CFG_CAP_QUEUE_LEN    6      /* mic frames queued for TX  (~190 ms)  */
#define CFG_PLAY_QUEUE_LEN   16     /* TTS frames queued for SDM (~512 ms)  */
#define CFG_PLAY_RING_SAMPLES 8192  /* SPSC ring feeding the SDM ISR        */
#define CFG_ANSWER_TEXT_LEN  192    /* answer text shown on screen          */
