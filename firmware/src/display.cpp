/*
 * display.cpp — ST7789V2 panel, LEDC backlight, the animated face, the
 *               control strip, the volume HUD, the text pager and the
 *               parent menu.
 *
 * Rendering strategy (see display.h / README):
 *   - one reusable 240x40 RGB565 sprite = 19200 bytes
 *   - every frame is redrawn into that sprite 7 times with a -40*y offset and
 *     pushed band by band.  TFT_eSprite clips every primitive against the
 *     sprite viewport, so drawing with off-screen coordinates is safe and
 *     cheap.  The face, the control strip, the HUD, the pager and the menu
 *     all share this ONE sprite — no second buffer, no framebuffer.
 *
 * Everything is built from circles, thick lines, thick elliptical arcs,
 * rounded rectangles and filled triangles — no bitmap assets.
 */
#include "display.h"

#include <math.h>
#include <string.h>

/* Drives the panel through Adafruit ST7789 + GFX. See tft_compat.h for why:
 * TFT_eSPI cannot work on ESP32-C3 with Arduino core 3.x, verified on
 * hardware against both its last release and its master branch. */
#include "tft_compat.h"

#include "config.h"
#include "settings.h"

namespace disp {

/* ------------------------------------------------------------------ *
 *  Panel + sprite                                                     *
 * ------------------------------------------------------------------ */
static TFT_eSPI    s_tft;
static TFT_eSprite s_band(&s_tft);

/* ------------------------------------------------------------------ *
 *  Palette (RGB565)                                                   *
 * ------------------------------------------------------------------ */
static uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static const uint16_t C_BG      = rgb(10, 16, 34);     /* deep night blue  */
static const uint16_t C_BG2     = rgb(18, 28, 56);     /* subtle vignette  */
static const uint16_t C_HEAD    = rgb(255, 214, 102);  /* warm yellow      */
static const uint16_t C_HEAD_SH = rgb(226, 168, 56);   /* head shadow rim  */
static const uint16_t C_EAR     = rgb(255, 224, 140);  /* ear fill         */
static const uint16_t C_EAR_IN  = rgb(255, 180, 190);  /* ear inner        */
static const uint16_t C_EYE     = rgb(255, 255, 255);
static const uint16_t C_PUPIL   = rgb(28, 34, 62);
static const uint16_t C_MOUTH   = rgb(126, 44, 62);
static const uint16_t C_CHEEK   = rgb(255, 150, 150);
static const uint16_t C_TEXT    = rgb(238, 244, 255);
static const uint16_t C_ACCENT  = rgb(96, 206, 255);
static const uint16_t C_ERR     = rgb(255, 110, 110);
static const uint16_t C_STRIP   = rgb(6, 10, 20);      /* control strip bg */
static const uint16_t C_DIM     = rgb(74, 85, 104);    /* inactive icon    */
static const uint16_t C_HUD_BG  = rgb(8, 12, 22);
static const uint16_t C_HUD_TRK = rgb(40, 52, 74);
static const uint16_t C_MENU_SEL= rgb(24, 44, 60);
static const uint16_t C_NOSE    = rgb(240, 132, 152);  /* rabbit nose       */
static const uint16_t C_TONGUE  = rgb(226, 120, 140);  /* inside the mouth  */
static const uint16_t C_WHISKER = rgb(255, 243, 224);  /* whiskers          */
static const uint16_t C_TEETH   = rgb(252, 252, 246);  /* buck teeth        */
static const uint16_t C_MOUTH_IN = rgb(58, 18, 28);    /* inside the mouth  */

/* Face geometry (absolute screen coordinates).
 *
 * Scaled to ~0.9 of the original and lifted 8 px. The original 76 px head at
 * cy 116 put its chin at y=192, while the status line now occupies 190..206, so
 * the two collided. The head now spans 40..176 and its halo ends at 188, just
 * clear of the text. Every feature offset below is 0.9x its old value. */
static const int FACE_CX = CFG_FACE_CX;                 /* 120, unchanged  */
static const int FACE_CY = CFG_FACE_CY;                 /* 108: lifted 8 px */
static const int FACE_R  = CFG_FACE_R;                  /* 68: was 76       */
static const int VIGNETTE_R = FACE_R + 12;              /* halo ends at 188 */

/* Rabbit ears: long upright capsules whose bases hide inside the head and whose
 * tips reach well above it. The first pass drew two r=22 circles, which read as
 * a bear (or a ball), not a rabbit - the ears are the whole giveaway. */
static const int EAR_BASE_DX = 30;                      /* base inside head */
static const int EAR_BASE_Y  = 66;
static const int EAR_TIP_DX  = 56;                      /* tips splay out   */
static const int EAR_TIP_Y   = 8;
static const int EAR_THICK   = 20;
static const int EAR_INNER   = 9;

static const int EYE_LX  = 91, EYE_RX = 149;            /* was 88 / 152    */
static const int EYE_Y   = 92;                          /* was 98          */
static const int EYE_R   = 18, PUPIL_R = 7;             /* was 20 / 8      */

static const int CHEEK_LX = 70, CHEEK_RX = 170;         /* was 64 / 176    */
static const int CHEEK_Y  = 122, CHEEK_R = 10;          /* was 132 / 11    */

static const int MOUTH_CY = CFG_MOUTH_CY;               /* 144: was 156     */

/* One-liner just above the control strip. Anchored to the strip rather than a
 * literal: Adafruit's scaled 5x7 font fills its whole 16 px cell at size 2,
 * where TFT_eSPI's font 2 left internal padding. A literal 196 therefore ran
 * the text to y=212 and the control strip (which starts at 208) painted over
 * the bottom of it. 18 = 16 px of glyph + 2 px of breathing room. */
static const int SHORT_TEXT_Y = CFG_STRIP_Y - 18;

/* Reading-mode header face, laid out for the top 88 px: ears 6..40, head
 * 35..85. Drawn by drawTinyRabbitFace - a separate, simplified design. */
static const int HDR_CX = 120, HDR_CY = 58, HDR_R = 23;
static const int HDR_EAR_BASE_DX = 12, HDR_EAR_BASE_Y = 38;
static const int HDR_EAR_TIP_DX  = 24, HDR_EAR_TIP_Y  = 7;
static const int HDR_EAR_THICK   = 9;

/* Parent-menu layout. */
static const int MENU_TOP     = 52;
static const int MENU_ITEM_H  = 27;
static const int MENU_HDR_Y   = 30;

/* ------------------------------------------------------------------ *
 *  Clipping-safe primitive helpers.  All coordinates are SPRITE-LOCAL *
 *  (caller subtracts the band offset); every primitive clips to the   *
 *  sprite viewport inside TFT_eSPI.                                   *
 * ------------------------------------------------------------------ */
static void pCircle(TFT_eSprite &s, int x, int y, int r, uint16_t c) {
  if (r > 0) s.fillCircle(x, y, r, c);
}

static void pLine(TFT_eSprite &s, int x0, int y0, int x1, int y1, int t,
                  uint16_t c) {
  int n = max(abs(x1 - x0), abs(y1 - y0));
  if (n == 0) { pCircle(s, x0, y0, t / 2, c); return; }
  for (int i = 0; i <= n; i++) {
    pCircle(s, x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, t / 2, c);
  }
}

/* Thick elliptical arc.  Angle 0 = +x (right), 90 = down (screen space). */
static void pArc(TFT_eSprite &s, int cx, int cy, int rx, int ry, int t,
                 int a0, int a1, uint16_t c) {
  if (a1 < a0) a1 += 360;
  for (int a = a0; a <= a1; a += 2) {
    float ra = a * 0.0174532925f;
    pCircle(s, cx + (int)(rx * cosf(ra)), cy + (int)(ry * sinf(ra)), t / 2, c);
  }
}

/* Filled triangle pointing left (right=false) or right (right=true). */
static void pTri(TFT_eSprite &s, int cx, int cy, int w, int h, bool right,
                 uint16_t c) {
  for (int i = 0; i <= h; i++) {
    const int dy = i - h / 2;
    const int ww = (h / 2 - abs(dy)) * (w / 2) / (h / 2 + 1) + 2;
    const int yy = cy + dy;
    if (right) pLine(s, cx - w / 2, yy, cx - w / 2 + ww, yy, 3, c);
    else       pLine(s, cx + w / 2, yy, cx + w / 2 - ww, yy, 3, c);
  }
}

/* ------------------------------------------------------------------ *
 *  Face parts                                                         *
 * ------------------------------------------------------------------ */
static void drawHead(TFT_eSprite &s, int cx, int cy, int r, uint16_t col) {
  pCircle(s, cx, cy, r, C_HEAD_SH);          /* shadow rim       */
  pCircle(s, cx, cy, r - 3, col);            /* head             */
}

/* Ear: an outer blob with a warm inner.  `wig` is a small horizontal offset
 * used for the tap-to-wiggle animation. */
/* One long rabbit ear for the main face. Drawn before the head so the base
 * disappears behind it. `wig` sways the tip (tap animation and while talking). */
static void drawRabbitEar(TFT_eSprite &s, int side, int bandY, int wig, int bob) {
  const int bx = FACE_CX + side * EAR_BASE_DX;
  const int tx = FACE_CX + side * EAR_TIP_DX + wig;
  const int by = EAR_BASE_Y - bandY + bob;
  const int ty = EAR_TIP_Y - bandY + bob;

  pLine(s, bx, by, tx, ty, EAR_THICK, C_HEAD_SH);       /* rim            */
  pLine(s, bx, by, tx, ty, EAR_THICK - 4, C_EAR);       /* ear body       */
  pLine(s, (bx + tx) / 2, (by + ty) / 2, tx, ty, EAR_INNER, C_EAR_IN);
}

static void drawEye(TFT_eSprite &s, int cx, int cy, int r, int pr, int pdx,
                    int pdy, bool closed, uint16_t pupilCol) {
  if (closed) {
    pLine(s, cx - r, cy, cx + r, cy, 5, C_PUPIL);
    return;
  }
  pCircle(s, cx, cy, r, C_EYE);
  pCircle(s, cx + pdx, cy + pdy, pr, pupilCol);
  pCircle(s, cx + pdx - pr / 2, cy + pdy - pr / 2, max(2, pr / 4), C_EYE);
}

/* Rabbit nose: a small downward-pointing triangle. */
static void drawNose(TFT_eSprite &s, int cx, int cy) {
  for (int i = 0; i <= 7; i++) {
    const int w = 11 - i;
    if (w > 0) pLine(s, cx - w / 2, cy + i, cx + w / 2, cy + i, 2, C_NOSE);
  }
}

/* Three whiskers a side, fanning outward and slightly up. */
static void drawWhiskers(TFT_eSprite &s, int cy) {
  for (int i = -1; i <= 1; i++) {
    pLine(s, CFG_MOUTH_CX - 18, cy + i * 4,
          CFG_MOUTH_CX - 52, cy + i * 9, 2, C_WHISKER);
    pLine(s, CFG_MOUTH_CX + 18, cy + i * 4,
          CFG_MOUTH_CX + 52, cy + i * 9, 2, C_WHISKER);
  }
}

/* Two buck teeth below a closed mouth - reads as a rabbit even with the ears
 * out of frame. */
static void drawTeeth(TFT_eSprite &s, int cx, int cy) {
  s.fillRect(cx - 6, cy, 5, 7, C_TEETH);
  s.fillRect(cx + 1, cy, 5, 7, C_TEETH);
  pLine(s, cx, cy, cx, cy + 7, 2, C_PUPIL);
}

/* Smooth the playback level. The server sends `level` about 20 times a second
 * and it swings hard between syllables; driving the head and mouth straight
 * from it made the whole face jitter. Faster attack than release, so the mouth
 * still tracks speech but settles instead of snapping. */
static float smoothLevel(float in) {
  static float cur = 0.0f;
  const float attack = 0.35f, release = 0.12f;
  cur += (in - cur) * (in > cur ? attack : release);
  if (cur < 0.0f) cur = 0.0f;
  if (cur > 1.0f) cur = 1.0f;
  return cur;
}

/* Talking mouth. The jaw DROPS: the upper lip stays put just under the nose and
 * whiskers, and only the lower edge moves. Growing the shape symmetrically
 * around its centre made a tall open mouth swallow the whiskers (they sit at
 * MOUTH_CY-16) and read as a hole punched in the face. */
static void drawMouthTalk(TFT_eSprite &s, float lv) {
  const int top = MOUTH_CY - 7;              /* fixed upper lip               */
  const int h = 4 + (int)(lv * 26.0f);       /* 4..30 px of jaw drop          */
  const int w = 26 + (int)(lv * 8.0f);       /* 26..34 px wide                */
  const int x = CFG_MOUTH_CX - w / 2;
  const int r = (w < h ? w : h) / 2 + 1;

  s.fillRoundRect(x - 3, top - 3, w + 6, h + 6, r + 2, C_MOUTH);   /* lips */
  s.fillRoundRect(x, top, w, h, r, C_MOUTH_IN);                    /* maw  */

  /* Two little incisors under the lip once the mouth is properly open - the
   * detail that actually says "rabbit" while it talks. */
  if (h >= 10) {
    const int tw = 7, th = 6;
    s.fillRect(CFG_MOUTH_CX - tw - 1, top + 1, tw, th, C_TEETH);
    s.fillRect(CFG_MOUTH_CX + 1, top + 1, tw, th, C_TEETH);
  }
  /* tongue, tucked at the bottom of the maw */
  const int th2 = max(4, h / 3);
  s.fillRoundRect(CFG_MOUTH_CX - th2, top + h - th2 - 1, th2 * 2, th2, th2 / 2,
                  C_TONGUE);
}

static void drawMouthSmile(TFT_eSprite &s, int open) {
  pArc(s, CFG_MOUTH_CX, MOUTH_CY - 4, 23, 14 + open, 8, 25, 155, C_MOUTH);
}

static void drawMouthOpen(TFT_eSprite &s, int h) {
  if (h < 4) h = 4;
  s.fillRoundRect(CFG_MOUTH_CX - 20, MOUTH_CY - h / 2, 40, h, h / 2, C_MOUTH);
  /* a tongue at the bottom of the opening, so talking looks alive rather than
   * like a hole being punched in the face */
  const int th = max(4, h / 3);
  s.fillRoundRect(CFG_MOUTH_CX - 9, MOUTH_CY + h / 2 - th - 1, 18, th, th / 2,
                  C_TONGUE);
}

static void drawMouthFlat(TFT_eSprite &s) {
  pLine(s, CFG_MOUTH_CX - 18, MOUTH_CY, CFG_MOUTH_CX + 18, MOUTH_CY, 5, C_MOUTH);
}

static void drawMouthSad(TFT_eSprite &s) {
  pArc(s, CFG_MOUTH_CX, MOUTH_CY + 12, 23, 14, 8, 205, 335, C_MOUTH);
}

/* ------------------------------------------------------------------ *
 *  Control-strip icons (drawn with primitives into the band sprite).  *
 *  cy is the sprite-local vertical centre of the button.              *
 * ------------------------------------------------------------------ */
/* Strip icons are authored at full size and scaled by ICON_S about their own
 * centre, so the three buttons resize from one place. 100 = original size. */
static const int ICON_S = 82;

static inline int isc(int v) { return (v * ICON_S) / 100; }

static void iconRepeat(TFT_eSprite &s, int cx, int cy, uint16_t c) {
  pArc(s, cx, cy, isc(15), isc(15), isc(4), 40, 320, c);
  pTri(s, cx - isc(11), cy + isc(6), isc(14), isc(12), true, c);
}

static void iconMic(TFT_eSprite &s, int cx, int cy, uint16_t c) {
  s.fillRoundRect(cx - isc(9), cy - isc(18), isc(18), isc(26), isc(9), c);
  pLine(s, cx - isc(12), cy + isc(4), cx - isc(12), cy + isc(12), isc(3), c);
  pLine(s, cx + isc(12), cy + isc(4), cx + isc(12), cy + isc(12), isc(3), c);
  pLine(s, cx - isc(12), cy + isc(12), cx + isc(12), cy + isc(12), isc(3), c);
}

static void iconVol(TFT_eSprite &s, int cx, int cy, uint16_t c) {
  pLine(s, cx - isc(13), cy - isc(6), cx - isc(6), cy - isc(6), isc(3), c);
  pLine(s, cx - isc(6), cy - isc(6), cx + isc(1), cy - isc(13), isc(3), c);
  pLine(s, cx + isc(1), cy - isc(13), cx + isc(1), cy + isc(13), isc(3), c);
  pLine(s, cx + isc(1), cy + isc(13), cx - isc(6), cy + isc(6), isc(3), c);
  pLine(s, cx - isc(6), cy + isc(6), cx - isc(13), cy + isc(6), isc(3), c);
  pArc(s, cx + isc(4), cy, isc(7), isc(7), isc(3), 300, 60, c);
  pArc(s, cx + isc(4), cy, isc(12), isc(12), isc(3), 300, 60, c);
}

static void iconStop(TFT_eSprite &s, int cx, int cy, uint16_t c) {
  s.fillRoundRect(cx - isc(12), cy - isc(12), isc(24), isc(24), isc(4), c);
}

static void iconCancel(TFT_eSprite &s, int cx, int cy, uint16_t c) {
  pLine(s, cx - isc(11), cy - isc(11), cx + isc(11), cy + isc(11), isc(5), c);
  pLine(s, cx + isc(11), cy - isc(11), cx - isc(11), cy + isc(11), isc(5), c);
}

static void iconArrow(TFT_eSprite &s, int cx, int cy, bool left, uint16_t c) {
  pTri(s, cx, cy, isc(16), isc(22), /*right=*/!left, c);
}

/* ------------------------------------------------------------------ *
 *  Control strip                                                      *
 * ------------------------------------------------------------------ */
/* mode: 0 = face states, 1 = reading (prev / repeat / next). */
static void drawStrip(TFT_eSprite &s, int bandY, int mode, UiState st,
                      uint16_t accent) {
  const int sy = CFG_STRIP_Y - bandY;          /* sprite-local strip top  */
  const int by = CFG_STRIP_Y + CFG_STRIP_H / 2 - bandY;   /* button centre  */

  s.fillRect(0, sy, CFG_DISPLAY_W, CFG_STRIP_H, C_STRIP);
  pLine(s, 0, sy, CFG_DISPLAY_W, sy, 2, rgb(30, 44, 66));

  if (mode == 1) {                              /* reading: ◀ ⏮ ▶        */
    iconArrow(s, CFG_STRIP_CX0, by, /*left=*/true, accent);
    iconRepeat(s, CFG_STRIP_CX1, by, accent);
    iconArrow(s, CFG_STRIP_CX2, by, /*left=*/false, accent);
    return;
  }

  /* left = repeat, right = volume (always). */
  iconRepeat(s, CFG_STRIP_CX0, by, accent);
  iconVol(s, CFG_STRIP_CX2, by, accent);

  /* middle depends on state; highlight it when it is an active action. */
  const bool active = (st != UiState::Idle && st != UiState::Boot &&
                       st != UiState::Wifi);
  if (active) {
    s.fillRoundRect(CFG_STRIP_CX1 - 33, sy + 11, 66, 50, 12,
                    rgb(20, 40, 56));
  }
  switch (st) {
    case UiState::Speaking: iconStop(s, CFG_STRIP_CX1, by, accent); break;
    case UiState::Thinking: iconCancel(s, CFG_STRIP_CX1, by, accent); break;
    default:                iconMic(s, CFG_STRIP_CX1, by, accent); break;
  }
}

/* ------------------------------------------------------------------ *
 *  Volume HUD                                                         *
 * ------------------------------------------------------------------ */
static void drawVolumeHud(TFT_eSprite &s, int bandY, uint8_t pct,
                          uint8_t limit) {
  /* Dim the face with a flat dark wash (sprites cannot alpha-blend cheaply),
   * then draw the bar. */
  const int fy = 0 - bandY;
  s.fillRect(0, fy, CFG_DISPLAY_W, CFG_FACE_H, C_HUD_BG);

  const int barX = 30, barW = 180, barY = 96 - bandY, barH = 26;
  s.setTextDatum(TC_DATUM);
  s.setTextColor(C_TEXT, C_HUD_BG);
  s.drawString("Volume", CFG_DISPLAY_W / 2, 66 - bandY, 4);

  s.fillRoundRect(barX, barY, barW, barH, 13, C_HUD_TRK);
  const int fillW = (barW * pct) / 100;
  if (fillW > 0) s.fillRoundRect(barX, barY, fillW, barH, 13, C_ACCENT);

  /* Tick at the volume limit — the ceiling the parent set. */
  const int tickX = barX + (barW * limit) / 100;
  s.fillRect(tickX - 1, barY - 6, 2, barH + 12, rgb(255, 210, 120));

  char buf[8];
  snprintf(buf, sizeof(buf), "%u%%", (unsigned)pct);
  s.setTextColor(C_TEXT, C_HUD_BG);
  s.drawString(buf, CFG_DISPLAY_W / 2, 140 - bandY, 4);

  s.setTextColor(rgb(139, 152, 168), C_HUD_BG);
  s.drawString("slide up / down", CFG_DISPLAY_W / 2, 182 - bandY, 2);
}

/* ------------------------------------------------------------------ *
 *  Text wrap + pagination (font 4, child-legible)                     *
 * ------------------------------------------------------------------ */
static const int READ_MAX_LINES = 24;
static const int READ_LINE_LEN  = 48;

static int linesPerPage() {
  const int h = CFG_STRIP_Y - CFG_READ_TEXT_Y;
  return h / CFG_READ_LINE_H;                 /* 4 for the default layout */
}

static int wrapLines(const char *text, char lines[READ_MAX_LINES][READ_LINE_LEN]) {
  int n = 0;
  if (text == nullptr) return 0;
  char cur[READ_LINE_LEN];
  cur[0] = '\0';
  int cl = 0;

  const char *p = text;
  while (*p) {
    while (*p == ' ') p++;
    if (*p == '\0') break;

    char word[READ_LINE_LEN];
    int wl = 0;
    while (*p && *p != ' ' && wl < READ_LINE_LEN - 1) word[wl++] = *p++;
    word[wl] = '\0';

    char trial[READ_LINE_LEN * 2];
    if (cl == 0) snprintf(trial, sizeof(trial), "%s", word);
    else         snprintf(trial, sizeof(trial), "%s %s", cur, word);

    if (cl == 0 || s_band.textWidth(trial, 4) <= CFG_READ_TEXT_W) {
      strncpy(cur, trial, READ_LINE_LEN - 1);
      cur[READ_LINE_LEN - 1] = '\0';
      cl = (int)strlen(cur);
    } else {
      if (n < READ_MAX_LINES) { strncpy(lines[n], cur, READ_LINE_LEN - 1);
                                lines[n][READ_LINE_LEN - 1] = '\0'; n++; }
      strncpy(cur, word, READ_LINE_LEN - 1);
      cur[READ_LINE_LEN - 1] = '\0';
      cl = (int)strlen(cur);
    }
  }
  if (cl > 0 && n < READ_MAX_LINES) {
    strncpy(lines[n], cur, READ_LINE_LEN - 1);
    lines[n][READ_LINE_LEN - 1] = '\0';
    n++;
  }
  return n;
}

uint16_t pageCount(const char *text) {
  char lines[READ_MAX_LINES][READ_LINE_LEN];
  const int total = wrapLines(text, lines);
  const int lpp = linesPerPage();
  if (lpp < 1) return 1;
  int pages = (total + lpp - 1) / lpp;
  if (pages < 1) pages = 1;
  return (uint16_t)pages;
}

/* ------------------------------------------------------------------ *
 *  Reading mode band: shrunk face header + a page of wrapped text     *
 * ------------------------------------------------------------------ */
/* The reading-mode header face: a SIMPLE rabbit, drawn from scratch.
 *
 * The main face cannot be shrunk. At a 25 px head radius the whiskers, buck
 * teeth, iris highlights and inner-ear shading all collapse into mush, and the
 * head reads as a smudge with ears stuck on it. This keeps only what survives
 * at this size - two long ears, two dot eyes, a small nose, a small mouth - and
 * drops everything else. Simple beats detailed at small sizes, every time.
 */
static void drawTinyRabbitFace(TFT_eSprite &s, int bandY, bool asleep,
                               bool speaking, bool blink, int bob, float lv) {
  const int cx = HDR_CX;
  const int cy = HDR_CY - bandY + bob;

  /* ears first: the head is drawn over their bases */
  for (int side = -1; side <= 1; side += 2) {
    const int bx = cx + side * HDR_EAR_BASE_DX;
    const int tx = cx + side * HDR_EAR_TIP_DX;
    const int by = HDR_EAR_BASE_Y - bandY + bob;
    const int ty = HDR_EAR_TIP_Y - bandY + bob;
    pLine(s, bx, by, tx, ty, HDR_EAR_THICK + 2, C_HEAD_SH);  /* rim  */
    pLine(s, bx, by, tx, ty, HDR_EAR_THICK, C_EAR);          /* body */
  }

  pCircle(s, cx, cy, HDR_R + 1, C_HEAD_SH);
  pCircle(s, cx, cy, HDR_R, C_HEAD);

  /* eyes: two dot eyes. Blink is a short dash, asleep is a soft closed curve. */
  const int ey = cy - 3;
  for (int side = -1; side <= 1; side += 2) {
    const int ex = cx + side * 9;
    if (asleep) {
      pArc(s, ex, ey, 5, 3, 2, 20, 160, C_PUPIL);
    } else if (blink) {
      pLine(s, ex - 4, ey, ex + 4, ey, 2, C_PUPIL);
    } else {
      pCircle(s, ex, ey, 4, C_PUPIL);
    }
  }

  /* nose: small, sits high so there is room for a mouth under it */
  s.fillRoundRect(cx - 2, cy + 5, 5, 4, 2, C_NOSE);

  /* mouth: ONE small smile. The classic two-lobe "w" needs more pixels than
   * this - at 23 px radius it merges with the nose and reads as a moustache. */
  if (speaking) {
    const int mh = 3 + (int)(lv * 6.0f);
    s.fillRoundRect(cx - 4, cy + 11, 8, mh, mh / 2, C_MOUTH_IN);
  } else {
    pArc(s, cx, cy + 13, 5, 3, 2, 25, 155, C_MOUTH);
  }
}

static void drawReadingBand(TFT_eSprite &s, int bandY, const Frame &f) {
  s.fillSprite(C_BG);

  /* --- header face (still animating) ------------------------------ */
  if (bandY < CFG_READ_HEADER_H) {
    const int bob = (int)(2.0f * sinf(f.nowMs * 0.0016f));
    const bool blink = ((f.nowMs % 4200) < 130);
    const bool asleep = (f.state == UiState::Boot || f.state == UiState::Wifi);
    drawTinyRabbitFace(s, bandY, asleep, f.state == UiState::Speaking,
                       blink, bob, smoothLevel(f.level));
    pLine(s, 0, CFG_READ_HEADER_H - bandY, CFG_DISPLAY_W,
          CFG_READ_HEADER_H - bandY, 2, rgb(30, 44, 66));
  }

  /* --- page counter ----------------------------------------------- */
  {
    char pc[16];
    snprintf(pc, sizeof(pc), "%u / %u", (unsigned)(f.page + 1),
             (unsigned)(f.pages < 1 ? 1 : f.pages));
    s.setTextDatum(TR_DATUM);
    s.setTextColor(rgb(120, 132, 150), C_BG);
    s.drawString(pc, CFG_DISPLAY_W - 10, 6 - bandY, 2);
    s.setTextDatum(TL_DATUM);
  }

  /* --- a page of text --------------------------------------------- */
  char lines[READ_MAX_LINES][READ_LINE_LEN];
  const int total = wrapLines(f.text, lines);
  const int lpp = linesPerPage();
  const int first = f.page * lpp;

  s.setTextDatum(TL_DATUM);
  s.setTextColor(C_TEXT, C_BG);
  for (int i = 0; i < lpp; i++) {
    const int li = first + i;
    if (li >= total) break;
    const int y = CFG_READ_TEXT_Y + i * CFG_READ_LINE_H - bandY;
    s.drawString(lines[li], CFG_READ_TEXT_X, y, 4);
  }

  /* --- strip: ◀ ⏮ ▶ ---------------------------------------------- */
  if (bandY + CFG_BAND_H > CFG_STRIP_Y) drawStrip(s, bandY, 1, f.state, C_ACCENT);
}

/* ------------------------------------------------------------------ *
 *  Parent menu band                                                   *
 * ------------------------------------------------------------------ */
static void menuValue(uint8_t i, char *buf, size_t n) {
  const settings::State &st = settings::get();
  switch (i) {
    case 0: snprintf(buf, n, "%u%%", (unsigned)st.volumeLimit); break;
    case 1: snprintf(buf, n, "%u%%", (unsigned)st.brightness); break;
    case 2:
      if (!st.muteEnabled) snprintf(buf, n, "off");
      else snprintf(buf, n, "%02u:%02u-%02u:%02u",
                    st.muteStartMin / 60, st.muteStartMin % 60,
                    st.muteEndMin / 60, st.muteEndMin % 60);
      break;
    case 3: snprintf(buf, n, "%s", st.language == settings::Lang::Chinese
                                        ? "\xE4\xB8\xAD\xE6\x96\x87" : "English");
      break;
    case 5: snprintf(buf, n, "%lu turns", (unsigned long)st.turnsSinceReset); break;
    default: buf[0] = '\0'; break;
  }
}

static void drawMenuBand(TFT_eSprite &s, int bandY, const Frame &f) {
  s.fillSprite(C_BG);

  /* header */
  s.setTextDatum(TL_DATUM);
  s.setTextColor(C_ACCENT, C_BG);
  s.drawString("Parent settings", 16, MENU_HDR_Y - 18 - bandY, 4);
  pLine(s, 0, MENU_HDR_Y - bandY, CFG_DISPLAY_W, MENU_HDR_Y - bandY, 2,
        rgb(30, 44, 66));

  const uint8_t count = settings::menuItemCount();
  for (uint8_t i = 0; i < count; i++) {
    const int y = MENU_TOP + i * MENU_ITEM_H;
    const int localY = y - bandY;
    const bool sel = (i == f.menuSel);

    if (sel) {
      s.fillRect(0, localY - 2, CFG_DISPLAY_W, MENU_ITEM_H - 2, C_MENU_SEL);
      pTri(s, 10, localY + 8, 8, 10, /*right=*/true, C_ACCENT);
    }
    s.setTextDatum(TL_DATUM);
    s.setTextColor(sel ? C_TEXT : rgb(160, 170, 186), C_BG);
    s.drawString(settings::menuLabel(i), 22, localY, 2);

    char val[24];
    menuValue(i, val, sizeof(val));
    if (val[0]) {
      s.setTextDatum(TR_DATUM);
      s.setTextColor(sel ? C_ACCENT : rgb(120, 132, 150), C_BG);
      s.drawString(val, CFG_DISPLAY_W - 12, localY, 2);
      s.setTextDatum(TL_DATUM);
    }
  }
}

/* ------------------------------------------------------------------ *
 *  Face band (idle / listening / thinking / speaking / error)         *
 * ------------------------------------------------------------------ */
/* Battery gauge, top right of the main face. The value was already sensed and
 * reported to the server, but nothing showed it to the person holding the box -
 * so a flat battery was invisible until it died. 3.30 V = empty, 4.20 V = full
 * for a single 18650. */
static void drawBatteryGauge(TFT_eSprite &s, int bandY, uint32_t mv) {
  /* Only draw for a value that could plausibly be a single 18650. With no
   battery fitted the divider is driven only by leakage and reads nonsense
   (near 0, or rail), and a misleading empty-battery icon is worse than none. */
  if (mv < 2500 || mv > 4600) return;
  const int w = 20, h = 10;
  const int x = CFG_DISPLAY_W - w - 8;
  const int y = 8 - bandY;

  s.drawRoundRect(x, y, w, h, 2, rgb(120, 132, 150));
  s.fillRect(x + w, y + 3, 2, h - 6, rgb(120, 132, 150));      /* nub */

  float f = (mv <= 3300) ? 0.0f : (mv >= 4200) ? 1.0f
                                             : (mv - 3300) / 900.0f;
  const int fillW = (int)((w - 4) * f);
  const uint16_t col = (mv < 3450) ? rgb(255, 92, 92)
                     : (mv < 3700) ? rgb(255, 190, 80)
                                   : rgb(120, 220, 140);
  if (fillW > 0) s.fillRect(x + 2, y + 2, fillW, h - 4, col);
}

static void drawFaceBand(TFT_eSprite &s, int bandY, const Frame &f) {
  s.fillSprite(C_BG);
  pCircle(s, FACE_CX, FACE_CY - bandY, VIGNETTE_R, C_BG2);   /* vignette */

  const UiState st = f.state;
  const bool blink = ((f.nowMs % 4200) < 130);
  /* Boot/Wifi: asleep until the box is on the network. */
  const bool asleep = (st == UiState::Boot || st == UiState::Wifi);
  const float lv = (st == UiState::Speaking) ? smoothLevel(f.level) : 0.0f;
  const float breath = sinf(f.nowMs * 0.0016f);
  int bob = (st == UiState::Idle || asleep) ? (int)(2.0f * breath) : 0;
  /* a very subtle swell while talking; the raw level made the head jitter */
  if (st == UiState::Speaking) bob = (int)(1.5f * lv);

  const int cy = FACE_CY - bandY + bob;
  const int ey = EYE_Y - bandY + bob;

  /* ears (behind the head): long rabbit ears, swaying on tap and while talking */
  int wig = 0;
  if (f.earWiggle) wig = (int)(4.0f * sinf(f.nowMs * 0.05f));
  if (st == UiState::Speaking) {
    /* a slow sway, not the level-driven flap that looked frantic */
    wig += (int)(3.0f * lv * sinf(f.nowMs * 0.006f));
  }
  drawRabbitEar(s, -1, bandY, -wig, bob);
  drawRabbitEar(s, +1, bandY, +wig, bob);

  /* head */
  uint16_t headCol = (st == UiState::Error) ? rgb(230, 190, 120) : C_HEAD;
  drawHead(s, FACE_CX, cy, FACE_R, headCol);

  /* eye tracking: pupils lean toward the finger */
  int tdx = 0, tdy = 0;
  if (f.eyeTrack) {
    tdx = (int)((f.eyeTrackX - FACE_CX) * 0.06f);
    tdy = (int)((f.eyeTrackY - EYE_Y) * 0.05f);
    if (tdx > 6)  tdx = 6;
    if (tdx < -6) tdx = -6;
    if (tdy > 4)  tdy = 4;
    if (tdy < -4) tdy = -4;
  }

  switch (st) {
    case UiState::Listening:
      drawEye(s, EYE_LX, ey, EYE_R + 3, PUPIL_R + 1, 0, 0, false, C_PUPIL);
      drawEye(s, EYE_RX, ey, EYE_R + 3, PUPIL_R + 1, 0, 0, false, C_PUPIL);
      pArc(s, EYE_LX, ey - 30, 18, 7, 4, 200, 340, C_PUPIL);
      pArc(s, EYE_RX, ey - 30, 18, 7, 4, 200, 340, C_PUPIL);
      break;
    case UiState::Thinking:
      drawEye(s, EYE_LX, ey, EYE_R, PUPIL_R, -3, -8, false, C_PUPIL);
      drawEye(s, EYE_RX, ey, EYE_R, PUPIL_R, 3, -8, false, C_PUPIL);
      break;
    case UiState::Error:
      pLine(s, EYE_LX - 15, ey - 13, EYE_LX + 15, ey + 13, 6, C_PUPIL);
      pLine(s, EYE_LX + 15, ey - 13, EYE_LX - 15, ey + 13, 6, C_PUPIL);
      pLine(s, EYE_RX - 15, ey - 13, EYE_RX + 15, ey + 13, 6, C_PUPIL);
      pLine(s, EYE_RX + 15, ey - 13, EYE_RX - 15, ey + 13, 6, C_PUPIL);
      break;
    case UiState::Speaking:
      /* calm and open, glancing very slightly: the old side-to-side wiggle
       * read as twitchy rather than alive */
      drawEye(s, EYE_LX, ey, EYE_R, PUPIL_R, 0, 1, blink, C_PUPIL);
      drawEye(s, EYE_RX, ey, EYE_R, PUPIL_R, 0, 1, blink, C_PUPIL);
      break;
    case UiState::Boot:
    case UiState::Wifi:
      /* asleep: gently closed eyes, a contented downward curve */
      pArc(s, EYE_LX, ey, 14, 8, 4, 20, 160, C_PUPIL);
      pArc(s, EYE_RX, ey, 14, 8, 4, 20, 160, C_PUPIL);
      break;
    default:   /* Boot / Wifi / Idle */
      drawEye(s, EYE_LX, ey, EYE_R, PUPIL_R, tdx, tdy, blink, C_PUPIL);
      drawEye(s, EYE_RX, ey, EYE_R, PUPIL_R, tdx, tdy, blink, C_PUPIL);
      break;
  }

  if (st != UiState::Error) {
    pCircle(s, CHEEK_LX, CHEEK_Y - bandY + bob, CHEEK_R, C_CHEEK);
    pCircle(s, CHEEK_RX, CHEEK_Y - bandY + bob, CHEEK_R, C_CHEEK);
    /* the rest of the rabbit furniture */
    drawNose(s, FACE_CX, MOUTH_CY - 22 - bandY + bob);
    drawWhiskers(s, MOUTH_CY - 16 - bandY + bob);
  }

  switch (st) {
    case UiState::Listening:
      drawMouthOpen(s, 16);
      pArc(s, FACE_CX + FACE_R + 6, cy, 9, 20, 4, 300, 60, C_ACCENT);
      pArc(s, FACE_CX - FACE_R - 6, cy, 9, 20, 4, 120, 240, C_ACCENT);
      break;
    case UiState::Thinking: {
      drawMouthFlat(s);
      int phase = (int)((f.nowMs / 350) % 3);
      for (int i = 0; i < 3; i++) {
        int r = (i == phase) ? 7 : 4;
        pCircle(s, 100 + i * 20, MOUTH_CY + 40 - bandY, r, C_ACCENT);
      }
      break;
    }
    case UiState::Speaking:
      drawMouthTalk(s, lv);
      break;
    case UiState::Boot:
    case UiState::Wifi:
      drawMouthFlat(s);          /* peaceful while asleep */
      break;
    case UiState::Error: drawMouthSad(s); break;
    default:
      drawMouthSmile(s, 0);
      drawTeeth(s, CFG_MOUTH_CX, MOUTH_CY + 12 - bandY + bob);
      break;
  }

  /* --- battery gauge: always visible on the main face -------------- */
  drawBatteryGauge(s, bandY, f.battMv);

  /* --- overlay: volume HUD replaces the face, else short text ----- */
  if (f.volumeHud) {
    drawVolumeHud(s, bandY, f.volumePct, f.volumeLimit);
  } else if (bandY + CFG_BAND_H > SHORT_TEXT_Y) {
    if (st == UiState::Error) {
      s.setTextDatum(TC_DATUM);
      s.setTextColor(C_ERR, C_BG);
      s.drawString("Oops! Try again", CFG_DISPLAY_W / 2, SHORT_TEXT_Y - bandY, 2);
    } else if (st == UiState::Wifi || st == UiState::Boot) {
      static const char *dots[] = {"", ".", "..", "..."};
      char buf[32];
      snprintf(buf, sizeof(buf), "Looking for Wi-Fi%s",
               dots[(f.nowMs / 400) % 4]);
      s.setTextDatum(TC_DATUM);
      s.setTextColor(C_TEXT, C_BG);
      s.drawString(buf, CFG_DISPLAY_W / 2, SHORT_TEXT_Y - bandY, 2);
    } else if (f.text && f.text[0]) {
      s.setTextDatum(TC_DATUM);
      s.setTextColor(C_TEXT, C_BG);
      s.drawString(f.text, CFG_DISPLAY_W / 2, SHORT_TEXT_Y - bandY, 2);
    }
  }

  /* --- control strip ---------------------------------------------- */
  if (bandY + CFG_BAND_H > CFG_STRIP_Y) {
    const uint16_t accent = (st == UiState::Error) ? C_ERR : C_ACCENT;
    drawStrip(s, bandY, 0, st, accent);
  }
}

/* ------------------------------------------------------------------ *
 *  One band dispatcher                                                *
 * ------------------------------------------------------------------ */
static void drawFrame(int bandY, const Frame &f) {
  TFT_eSprite &s = s_band;
  if (f.menuOpen)        drawMenuBand(s, bandY, f);
  else if (f.reading)    drawReadingBand(s, bandY, f);
  else                   drawFaceBand(s, bandY, f);
}

/* ------------------------------------------------------------------ *
 *  Public API                                                         *
 * ------------------------------------------------------------------ */
void begin() {
  s_tft.init();
  s_tft.setRotation(0);              /* portrait; ST7789 rowstart=20       */
  s_tft.fillScreen(C_BG);

  s_band.setColorDepth(16);
  s_band.createSprite(CFG_DISPLAY_W, CFG_BAND_H);   /* 19200 bytes        */
  s_band.setTextWrap(false);

  setBacklight(CFG_BRIGHT_DEF);      /* dimmed start: no white boot flash  */
}

/* Backlight level actually in use (last non-zero) and the panel power state.
 * s_screenOn starts true because begin() lights the panel. */
static uint8_t s_brightPct = CFG_BRIGHT_DEF;
static bool    s_screenOn  = true;

void setBacklight(uint8_t percent) {
  if (percent > 100) percent = 100;
  /* Remember the last non-blank level so waking restores what the user chose
   * rather than snapping back to a default. */
  if (percent > 0) s_brightPct = percent;
  uint32_t duty = (255u * percent) / 100u;
  static bool attached = false;
  if (!attached) {
    ledcAttach(CFG_PIN_LCD_BL, 5000, 8);   /* 5 kHz, 8-bit — no audible whine */
    attached = true;
  }
  ledcWrite(CFG_PIN_LCD_BL, duty);
}

bool screenOn() { return s_screenOn; }

void setScreenOn(bool on) {
  if (on == s_screenOn) return;
  s_screenOn = on;
  if (on) {
    /* DISPON before the backlight, or the first frame flashes bright on stale
     * pixels. */
    s_tft.enableDisplay(true);
    setBacklight(s_brightPct);
    Serial.printf("[disp] screen on (backlight %u%%)\n", (unsigned)s_brightPct);
  } else {
    /* Backlight down first so the panel never shows a visible blank/white. */
    setBacklight(0);
    s_tft.enableDisplay(false);
    Serial.println("[disp] screen off (energy saving)");
  }
}

void render(const Frame &f) {
  for (int b = 0; b < CFG_BAND_COUNT; b++) {
    const int y0 = b * CFG_BAND_H;
    drawFrame(y0, f);
    s_band.pushSprite(0, y0);
  }
}

}  // namespace disp
