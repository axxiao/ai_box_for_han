/*
 * ST7789V2 display + CST816S touch bring-up test.
 *
 *   LCD_CLK GPIO4   LCD_DC GPIO5   LCD_DIN GPIO6   LCD_CS GPIO7   LCD_BL GPIO9
 *   TP_SDA  GPIO0   TP_SCL GPIO1
 *   LCD_RST and TP_RST are tied to the ESP32 EN pin, so there is no reset GPIO.
 *
 * Sequence:
 *   1. colour bars for 900 ms  - proves the panel, the SPI wiring and RGB order
 *   2. an idle screen with a rabbit face and "touch the screen"
 *   3. on the first touch, freeze on a result screen showing coordinates and
 *      the decoded gesture, then stop polling
 *
 * I2C runs at 100 kHz rather than the 400 kHz the final firmware will use.
 * At 100 kHz almost any pull-up value works, which removes the 4.7 k vs 10 k
 * question from the equation while bringing the panel up.
 */

#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>

#define PIN_LCD_CLK 4
#define PIN_LCD_DC  5
#define PIN_LCD_DIN 6
#define PIN_LCD_CS  7
#define PIN_LCD_BL  9

#define PIN_TP_SDA  0
#define PIN_TP_SCL  1

#define TFT_W 240
#define TFT_H 280

#define CST816S_ADDR   0x15
#define REG_GESTURE    0x01
#define REG_FINGERNUM  0x02
#define REG_XH         0x03
#define REG_YH         0x05
#define REG_CHIPID     0xA7

/* mandatory init - the chip is unusable without these */
#define REG_AUTOSLEEP  0xFE
#define REG_LONGPRESS  0xFC
#define REG_MOTION     0xEC

#define C_BLACK   0x0000
#define C_WHITE   0xFFFF
#define C_RED     0xF800
#define C_GREEN   0x07E0
#define C_BLUE    0x001F
#define C_YELLOW  0xFFE0
#define C_CYAN    0x07FF
#define C_MAGENTA 0xF81F
#define C_ORANGE  0xFD20
#define C_BG      0x18E3
#define C_ACCENT  0xFE60
#define C_FUR     0xEF7D
#define C_EAR     0xFDA0

Adafruit_ST7789 tft(&SPI, PIN_LCD_CS, PIN_LCD_DC, -1);

/* ------------------------------------------------------------------ I2C */

static bool cstWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(CST816S_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static bool cstRead(uint8_t reg, uint8_t *buf, uint8_t len) {
  Wire.beginTransmission(CST816S_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)CST816S_ADDR, len) != len) return false;
  for (uint8_t i = 0; i < len; i++) buf[i] = (uint8_t)Wire.read();
  return true;
}

static const char *gestureName(uint8_t g) {
  switch (g) {
    case 0x01: return "slide up";
    case 0x02: return "slide down";
    case 0x03: return "slide left";
    case 0x04: return "slide right";
    case 0x05: return "single click";
    case 0x0B: return "double click";
    case 0x0C: return "long press";
    default:   return "-";
  }
}

/* ------------------------------------------------------------------ drawing */

static void drawBars() {
  static const uint16_t cols[8] = {C_RED, C_ORANGE, C_YELLOW, C_GREEN,
                                   C_CYAN, C_BLUE, C_MAGENTA, C_WHITE};
  int w = TFT_W / 8;
  for (int i = 0; i < 8; i++) {
    tft.fillRect(i * w, 0, w, TFT_H, cols[i]);
  }
}

/* A simple rabbit - on brand, and it exercises circles and round rects. */
static void drawRabbit(int cx, int cy) {
  tft.fillRoundRect(cx - 34, cy - 78, 22, 60, 11, C_FUR);   /* left ear  */
  tft.fillRoundRect(cx + 12, cy - 78, 22, 60, 11, C_FUR);   /* right ear */
  tft.fillRoundRect(cx - 30, cy - 74, 14, 50, 7, C_EAR);    /* inner     */
  tft.fillRoundRect(cx + 16, cy - 74, 14, 50, 7, C_EAR);

  tft.fillCircle(cx, cy, 46, C_FUR);                        /* head */
  tft.fillCircle(cx - 18, cy - 8, 6, C_BLACK);              /* eyes */
  tft.fillCircle(cx + 18, cy - 8, 6, C_BLACK);
  tft.fillCircle(cx - 16, cy - 10, 2, C_WHITE);             /* glints */
  tft.fillCircle(cx + 20, cy - 10, 2, C_WHITE);
  tft.fillTriangle(cx - 7, cy + 14, cx + 7, cy + 14, cx, cy + 23, C_EAR);
  tft.drawFastHLine(cx - 12, cy + 30, 8, C_BLACK);          /* whiskers */
  tft.drawFastHLine(cx + 4, cy + 30, 8, C_BLACK);
}

static void drawIdle() {
  tft.fillScreen(C_BG);
  tft.setTextColor(C_ACCENT, C_BG);
  tft.setTextSize(3);
  tft.setCursor(66, 12);
  tft.print("Tuobi");

  drawRabbit(TFT_W / 2, 168);

  tft.setTextSize(2);
  tft.setTextColor(C_WHITE, C_BG);
  tft.setCursor(28, 244);
  tft.print("Touch the screen");
}

static void drawTouched(uint8_t gesture, uint16_t x, uint16_t y) {
  tft.fillScreen(C_GREEN);
  tft.setTextColor(C_BLACK, C_GREEN);
  tft.setTextSize(3);
  tft.setCursor(30, 40);
  tft.print("TOUCHED!");

  tft.setTextSize(2);
  tft.setCursor(30, 110);
  tft.printf("x = %u", x);
  tft.setCursor(30, 140);
  tft.printf("y = %u", y);
  tft.setCursor(30, 170);
  tft.printf("g = %s", gestureName(gesture));

  tft.setTextSize(1);
  tft.setCursor(30, 230);
  tft.print("polling stopped - frozen");
}

/* ------------------------------------------------------------------ setup */

void setup() {
  Serial.begin(115200);
  delay(1500);

  Serial.println();
  Serial.println("=========================================");
  Serial.println(" display + touch bring-up");
  Serial.println("=========================================");

  pinMode(PIN_LCD_BL, OUTPUT);
  digitalWrite(PIN_LCD_BL, HIGH);          /* backlight on - GPIO9 is the BOOT
                                              strap, HIGH is its normal state */
  Serial.println(" backlight: GPIO9 HIGH");

  SPI.begin(PIN_LCD_CLK, -1, PIN_LCD_DIN, -1);
  tft.init(240, 280);                      /* 240x280 visible in a 240x320 GRAM */
  tft.setRotation(0);
  Serial.println(" ST7789 init done (240x280, row offset 20)");

  Serial.print(" colour bars...");
  drawBars();
  delay(900);
  Serial.println(" shown");

  Wire.begin(PIN_TP_SDA, PIN_TP_SCL, 100000);
  delay(50);

  /* is anything on the bus at all? */
  Serial.print(" I2C scan:");
  int found = 0;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      Serial.printf(" 0x%02X", a);
      found++;
    }
  }
  if (!found) Serial.print(" (nothing)");
  Serial.println();

  uint8_t id = 0;
  bool ok = cstRead(REG_CHIPID, &id, 1);
  Serial.printf(" CST816S chip ID @0xA7: %s 0x%02X %s\n",
                ok ? "read" : "READ FAILED", id,
                (ok && id == 0xB5) ? "(expected 0xB5 - OK)" : "(expected 0xB5)");

  cstWrite(REG_AUTOSLEEP, 0x01);           /* DisAutoSleep */
  cstWrite(REG_LONGPRESS, 0x02);           /* 2 s long press (default is 10 s) */
  cstWrite(REG_MOTION,    0x01);           /* EnDClick */
  Serial.println(" CST816S init writes sent");

  drawIdle();
  Serial.println(" idle screen shown - waiting for touch");
}

/* ------------------------------------------------------------------ loop */

void loop() {
  static bool done = false;
  if (done) {
    delay(1000);
    return;
  }

  uint8_t fingers = 0;
  if (cstRead(REG_FINGERNUM, &fingers, 1) && fingers > 0) {
    uint8_t raw[4] = {0};
    uint8_t g = 0;
    cstRead(REG_GESTURE, &g, 1);
    cstRead(REG_XH, raw, 4);
    uint16_t x = ((uint16_t)(raw[0] & 0x0F) << 8) | raw[1];
    uint16_t y = ((uint16_t)(raw[2] & 0x0F) << 8) | raw[3];

    Serial.printf(" TOUCH  fingers=%u  x=%u y=%u  gesture=0x%02X (%s)\n",
                  fingers, x, y, g, gestureName(g));
    drawTouched(g, x, y);
    done = true;                            /* stop polling, freeze the screen */
    Serial.println(" frozen - reflash or reset to run again");
    return;
  }
  delay(25);
}
