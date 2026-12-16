/*
 * HOST STUB — hand-written stand-in for bodmer/TFT_eSPI.h so the firmware
 * .cpp files can be syntax-checked on the host with g++ -fsyntax-only.
 * Signatures mirror the real library (TFT_eSPI 2.5.x); behaviour is empty.
 * The real clipping contract (drawPixel/fillRect/drawString clip against the
 * sprite viewport) is documented in display.cpp and was checked against the
 * upstream Sprite.cpp.
 */
#pragma once
#include "Arduino.h"

#define TFT_BLACK 0x0000
#define TFT_WHITE 0xFFFF

/* Text datum codes (subset of the real library's Section 5). */
#define TL_DATUM 0
#define TC_DATUM 1
#define TR_DATUM 2
#define ML_DATUM 3
#define MC_DATUM 4
#define MR_DATUM 5
#define BL_DATUM 6
#define BC_DATUM 7
#define BR_DATUM 8

class TFT_eSPI {
public:
  TFT_eSPI(int16_t w = 0, int16_t h = 0);
  void init(uint8_t tc = 0);
  void begin(uint8_t tc = 0);
  void setRotation(uint8_t);
  void fillScreen(uint32_t);
  void setSwapBytes(bool);
  /* graphics + text (all clip against the current viewport) */
  void fillRect(int32_t, int32_t, int32_t, int32_t, uint32_t);
  void drawRect(int32_t, int32_t, int32_t, int32_t, uint32_t);
  void fillCircle(int32_t, int32_t, int32_t, uint32_t);
  void fillRoundRect(int32_t, int32_t, int32_t, int32_t, int32_t, uint32_t);
  void drawFastHLine(int32_t, int32_t, int32_t, uint32_t);
  void drawFastVLine(int32_t, int32_t, int32_t, uint32_t);
  void setTextDatum(uint8_t);
  void setTextColor(uint16_t, uint16_t, bool = false);
  void setTextColor(uint16_t);
  void setTextWrap(bool, bool = false);
  void setTextSize(uint8_t);
  int16_t drawString(const char *, int32_t, int32_t, uint8_t);
  int16_t drawString(const char *, int32_t, int32_t);
  int16_t textWidth(const char *, uint8_t);
  int16_t textWidth(const char *);
  int16_t fontHeight(uint8_t);
};

class TFT_eSprite : public TFT_eSPI {
public:
  TFT_eSprite(TFT_eSPI *);
  void  setColorDepth(int8_t);
  void *createSprite(int16_t, int16_t, uint8_t frames = 1);
  void  fillSprite(uint32_t);
  void  pushSprite(int32_t, int32_t);
  void  deleteSprite(void);
};
