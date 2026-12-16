/*
 * display.h — ST7789V2 panel and the animated face.
 *
 * The panel's controller RAM is 240x320 but only 240x280 is visible, so the
 * y-offset of 20 is applied by TFT_eSPI itself (ST7789_Rotation.h sets
 * rowstart=20 when TFT_HEIGHT==280, which we enable with -DCGRAM_OFFSET).
 *
 * MEMORY CONTRACT: we must NOT allocate a full 240x280x2 = 134400 byte
 * framebuffer.  A single 240x40 TFT_eSprite (19200 bytes) is re-used for each
 * of the 7 horizontal bands and pushed to the panel in turn.  The control
 * strip, the volume HUD, the text pager and the parent menu ALL draw through
 * that same sprite — there is no second buffer.  Verified against TFT_eSPI:
 * TFT_eSprite::drawPixel/drawFastHLine/drawFastVLine clip against the sprite
 * viewport (set to the sprite size in createSprite), and fillRect/fillCircle/
 * fillRoundRect/drawString all route through those clipped primitives, so
 * off-screen coordinates are cheap no-ops.
 */
#pragma once

#include "app.h"
#include "gesture.h"

namespace disp {

/* Initialise the panel, backlight and the band sprite. */
void begin();

/* 0..100 %, LEDC-PWM on CFG_PIN_LCD_BL. */
void setBacklight(uint8_t percent);

/* Energy saving. setScreenOn(false) drops the backlight to 0 and tells the
 * panel DISPOFF; setScreenOn(true) restores the brightness the user chose.
 * The panel keeps its GRAM through DISPOFF, so waking needs no redraw. */
void setScreenOn(bool on);
bool screenOn();

/* Everything the renderer needs for one frame.  Filled by main.cpp each frame
 * from the current state, the settings and the transient UI flags. */
struct Frame {
  UiState  state;          /* what the face is showing                    */
  uint32_t nowMs;          /* millis() — drives all animation              */
  float    level;          /* 0..1 playback amplitude (mouth)              */
  const char *text;        /* answer text (may be nullptr/empty)           */

  /* --- reading mode (long answer paged) --------------------------- */
  bool     reading;        /* text is longer than one page                 */
  uint16_t page;           /* 0-based current page                         */
  uint16_t pages;          /* total pages (>1 for reading mode)            */

  /* --- volume HUD ------------------------------------------------- */
  bool     volumeHud;      /* draw the transient volume bar                */
  uint8_t  volumePct;      /* current volume 0..100                        */
  uint8_t  volumeLimit;    /* limit shown as a tick on the bar             */

  /* --- parent menu ------------------------------------------------ */
  bool     menuOpen;
  uint8_t  menuSel;

  /* --- playful state ---------------------------------------------- */
  bool     earWiggle;      /* ears are wiggling                            */
  bool     eyeTrack;       /* eyes follow the finger                       */
  int16_t  eyeTrackX;      /* finger x (screen coords)                     */
  int16_t  eyeTrackY;      /* finger y (screen coords)                     */
  uint32_t battMv;         /* battery millivolts, 0 == not measured yet     */
};

/* Render one full frame (7 bands).  Called from the main loop. */
void render(const Frame &f);

/* Number of text pages a string needs in reading mode (1 == fits).  Uses the
 * same word-wrap as render(), so the page counter is always consistent. */
uint16_t pageCount(const char *text);

}  // namespace disp
