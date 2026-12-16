/*
 * tft_compat.h — drive the ST7789V2 with Adafruit's libraries, using the
 *                TFT_eSPI API surface that display.cpp was written against.
 *
 * WHY THIS EXISTS
 * TFT_eSPI cannot drive this panel on an ESP32-C3 running Arduino core 3.x.
 * Both available versions were verified on hardware:
 *   2.5.43  -> store fault at address 0x10 (its C3 header derives the SPI
 *              register pointers from REG_SPI_BASE(), which stopped resolving
 *              in IDF 5.x, so _spi_user is NULL)
 *   master  -> null pointer fixed, but hangs forever in SPI_BUSY_CHECK
 *              waiting on SPI_USR; the watchdog kills it after 10 s
 * Adafruit_ST7789 + GFX does work on this panel (proven in firmware/display_test).
 *
 * display.cpp draws almost entirely with fillCircle / fillRect / fillRoundRect,
 * which Adafruit_GFX provides, so only a thin adapter is needed instead of
 * rewriting 627 lines. The surface actually used is:
 *
 *   TFT_eSPI    : init(), setRotation(), fillScreen()
 *   TFT_eSprite : createSprite(), setColorDepth(), setTextWrap(), fillSprite(),
 *                 pushSprite(), drawString(), setTextDatum(), setTextColor(),
 *                 textWidth()
 *
 * DIFFERENCES FROM TFT_eSPI (deliberate, documented, not accidental):
 *  - Fonts are approximated with Adafruit's built-in 5x7 font scaled up.
 *    TFT_eSPI's font 2 (16 px) -> size 2 (16 px), font 4 (26 px) -> size 3
 *    (24 px). Metrics and glyph shapes differ, so paging and exact centring
 *    will shift slightly compared with the TFT_eSPI design.
 *  - The band canvas is allocated once at CFG_DISPLAY_W x CFG_BAND_H, so
 *    createSprite() only records the request rather than reallocating. That is
 *    exactly how display.cpp uses it (one fixed 240x40 band, reused 7 times).
 *  - Only the top-aligned datums are implemented, because those are the only
 *    ones display.cpp uses (TL, TC, TR).
 */
#pragma once

#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>

#include "config.h"

/* TFT_eSPI text datums. Only TL/TC/TR are honoured; the rest exist so that a
 * future call site compiles instead of silently doing the wrong thing. */
enum {
  TL_DATUM = 0, TC_DATUM = 1, TR_DATUM = 2,
  ML_DATUM = 3, MC_DATUM = 4, MR_DATUM = 5,
  BL_DATUM = 6, BC_DATUM = 7, BR_DATUM = 8
};

class TFT_eSprite;

/* The panel. Adafruit_ST7789 with TFT_eSPI's no-argument init(). */
class TFT_eSPI : public Adafruit_ST7789 {
 public:
  TFT_eSPI()
      : Adafruit_ST7789(&SPI, CFG_PIN_LCD_CS, CFG_PIN_LCD_DC, -1) {}

  /* LCD_RST is tied to the ESP32 EN pin, hence -1 above. */
  void init() {
    SPI.begin(CFG_PIN_LCD_CLK, -1, CFG_PIN_LCD_DIN, -1);
    /* Adafruit_SPITFT defaults _freq to 0, and SPISettings(0, ...) never
     * completes a transaction -- the first band push then blocks forever and
     * the task watchdog fires at 10 s. Pin the clock explicitly. 40 MHz is
     * what the TFT_eSPI config used and the panel handles it fine. */
    setSPISpeed(40000000);
    Adafruit_ST7789::init(240, 280);   /* 240x280 visible in a 240x320 GRAM */
  }
};

/* The reusable band canvas. Derives from GFXcanvas16 so every Adafruit GFX
 * primitive works on it unchanged, and display.cpp's helpers take a reference
 * to it exactly as they did with TFT_eSprite. */
class TFT_eSprite : public GFXcanvas16 {
 public:
  explicit TFT_eSprite(TFT_eSPI *tft)
      : GFXcanvas16(CFG_DISPLAY_W, CFG_BAND_H), _tft(tft) {}

  void setColorDepth(uint8_t /*bits*/) {}   /* canvas is already RGB565 */

  void createSprite(int16_t w, int16_t h) {
    /* Fixed-size canvas: record only. Assert-on-mismatch is not worth a
     * runtime cost; display.cpp always asks for exactly CFG_DISPLAY_W x
     * CFG_BAND_H. */
    (void)w;
    (void)h;
  }

  /* Adafruit GFX 1.13 declares setTextWrap(bool) with a single argument, so
   * there is nothing to forward -- it inherits straight through, which is what
   * display.cpp calls. */

  void fillSprite(uint16_t colour) { fillScreen(colour); }

  void pushSprite(int16_t x, int16_t y) {
    if (_tft) _tft->drawRGBBitmap(x, y, getBuffer(), WIDTH, HEIGHT);
  }

  void setTextDatum(uint8_t datum) { _datum = datum; }

  /* TFT_eSPI takes the font as a drawString argument; Adafruit sets a size. */
  void drawString(const char *str, int16_t x, int16_t y, uint8_t font) {
    applyFont(font);
    int16_t dx = 0;
    if (_datum == TC_DATUM || _datum == BC_DATUM || _datum == MC_DATUM) {
      dx = -(int16_t)(measure(str) / 2);
    } else if (_datum == TR_DATUM || _datum == BR_DATUM || _datum == MR_DATUM) {
      dx = -(int16_t)measure(str);
    }
    setCursor(x + dx, y);
    print(str);
  }

  int16_t textWidth(const char *str, uint8_t font) {
    applyFont(font);
    return measure(str);
  }

 private:
  /* TFT_eSPI font number -> Adafruit text size, chosen to match the cap height
   * as closely as the built-in font allows. */
  void applyFont(uint8_t font) {
    uint8_t size;
    switch (font) {
      case 1:  size = 1; break;
      case 2:  size = 2; break;   /* TFT font 2 is 16 px -> 8*2 */
      case 4:  size = 3; break;   /* TFT font 4 is 26 px -> 8*3 */
      case 6:  size = 3; break;
      case 7:  size = 4; break;
      case 8:  size = 4; break;
      default: size = 1; break;
    }
    setTextSize(size);
  }

  int16_t measure(const char *str) {
    int16_t x1 = 0, y1 = 0;
    uint16_t w = 0, h = 0;
    getTextBounds(str, 0, 0, &x1, &y1, &w, &h);
    return (int16_t)w;
  }

  TFT_eSPI *_tft;
  uint8_t   _datum = TL_DATUM;
};