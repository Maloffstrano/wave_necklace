#include <Arduino.h>
#include <NecklaceBoard.h>
#include "NameLabel.h"
#include "Scale.h"
#include "esp_heap_caps.h"

// The same size to the eye on both boards: 18 pt on the 360 px screen,
// 24 pt on the 466 px one (1.3x the pixels).
#if NECKLACE_BOARD_AMOLED175
#include "FreeSerifItalic24pt7b.h"
static const GFXfont &FONT = FreeSerifItalic24pt7b;
#else
#include "FreeSerifItalic18pt7b.h"
static const GFXfont &FONT = FreeSerifItalic18pt7b;
#endif

using namespace NecklaceBoard;

// The box the label lives in, centred, near the bottom of the circle.
static const int16_t BOX_W = (int16_t)(220 * SCALE), BOX_H = (int16_t)(50 * SCALE);
static const int16_t BOX_X = (WIDTH - BOX_W) / 2;
static const int16_t BOX_Y = HEIGHT - (int16_t)(40 * SCALE) - BOX_H;

static const uint32_t POP_MS = 150, HOLD_MS = 1000, FADE_MS = 500;
static const int SHADOW_R = 2;                      // blur radius, px
static const int SHADOW_DX = 1, SHADOW_DY = 2;      // offset down-right, px
static const int SHADOW_DARKEN = 170;               // at full shadow, keep (256 - this) / 256 of the liquid

const GFXfont &labelFont() { return FONT; }

bool NameLabel::begin() {
  size_t n = (size_t)BOX_W * BOX_H;
  text_ = (uint8_t *)heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  shadow_ = (uint8_t *)heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return text_ && shadow_;
}

void NameLabel::show(const char *s) {
  if (!text_) return;
  memset(text_, 0, (size_t)BOX_W * BOX_H);

  // Width first, to centre it.
  int w = 0;
  for (const char *p = s; *p; p++) {
    if (*p < FONT.first || *p > FONT.last) continue;
    w += FONT.glyph[*p - FONT.first].xAdvance;
  }
  int x = (BOX_W - w) / 2;
  const int baseline = BOX_H - (int)(14 * SCALE);  // room below for descenders (y in "Mercury")

  // Glyph bitmaps: rows of bits, MSB first, packed continuously.
  for (const char *p = s; *p; p++) {
    if (*p < FONT.first || *p > FONT.last) continue;
    const GFXglyph &g = FONT.glyph[*p - FONT.first];
    const uint8_t *bits = FONT.bitmap + g.bitmapOffset;
    int bit = 0;
    for (int gy = 0; gy < g.height; gy++) {
      for (int gx = 0; gx < g.width; gx++, bit++) {
        if (!(bits[bit >> 3] & (0x80 >> (bit & 7)))) continue;
        int px = x + g.xOffset + gx, py = baseline + g.yOffset + gy;
        if (px >= 0 && px < BOX_W && py >= 0 && py < BOX_H) text_[py * BOX_W + px] = 255;
      }
    }
    x += g.xAdvance;
  }

  // Shadow: the letters blurred (box blur, separable) and moved down-right.
  static const int K = 2 * SHADOW_R + 1;
  uint16_t *tmp = (uint16_t *)heap_caps_malloc((size_t)BOX_W * BOX_H * 2, MALLOC_CAP_8BIT);
  if (tmp) {
    for (int y = 0; y < BOX_H; y++) {
      for (int xx = 0; xx < BOX_W; xx++) {
        int sum = 0;
        for (int k = -SHADOW_R; k <= SHADOW_R; k++) {
          int sx = xx - SHADOW_DX + k;
          if (sx >= 0 && sx < BOX_W) sum += text_[y * BOX_W + sx];
        }
        tmp[y * BOX_W + xx] = sum;
      }
    }
    for (int y = 0; y < BOX_H; y++) {
      for (int xx = 0; xx < BOX_W; xx++) {
        int sum = 0;
        for (int k = -SHADOW_R; k <= SHADOW_R; k++) {
          int sy = y - SHADOW_DY + k;
          if (sy >= 0 && sy < BOX_H) sum += tmp[sy * BOX_W + xx];
        }
        int v = sum * 2 / (K * K);  // x2: solid right behind the letters, soft at the edge
        shadow_[y * BOX_W + xx] = v > 255 ? 255 : v;
      }
    }
    heap_caps_free(tmp);
  } else {
    memset(shadow_, 0, (size_t)BOX_W * BOX_H);
  }

  // Only the rows with something in them need composing.
  used0_ = BOX_H;
  used1_ = 0;
  for (int y = 0; y < BOX_H; y++) {
    for (int xx = 0; xx < BOX_W; xx++) {
      if (shadow_[y * BOX_W + xx] | text_[y * BOX_W + xx]) {
        if (y < used0_) used0_ = y;
        used1_ = y + 1;
        break;
      }
    }
  }
  shownMs_ = millis();
  level_ = 1;  // visible from the next update()
}

void NameLabel::update() {
  if (!level_) return;
  uint32_t t = millis() - shownMs_;
  if (t < POP_MS) level_ = 1 + (int)(255 * t / POP_MS);
  else if (t < POP_MS + HOLD_MS) level_ = 256;
  else if (t < POP_MS + HOLD_MS + FADE_MS) level_ = 256 - (int)(256 * (t - POP_MS - HOLD_MS) / FADE_MS);
  else level_ = 0;
}

void NameLabel::compose(uint16_t *pixels, int16_t y0, int16_t rows) const {
  if (!level_) return;
  int16_t top = BOX_Y + used0_, bottom = BOX_Y + used1_;
  int16_t r0 = top > y0 ? top : y0, r1 = bottom < y0 + rows ? bottom : y0 + rows;
  const int lv = level_;
  for (int16_t y = r0; y < r1; y++) {
    const uint8_t *tx = text_ + (size_t)(y - BOX_Y) * BOX_W;
    const uint8_t *sh = shadow_ + (size_t)(y - BOX_Y) * BOX_W;
    uint16_t *row = pixels + (size_t)(y - y0) * WIDTH + BOX_X;
    for (int i = 0; i < BOX_W; i++) {
      int s = sh[i], a = tx[i];
      if (!(s | a)) continue;
      uint16_t c = (uint16_t)((row[i] >> 8) | (row[i] << 8));  // panel order -> RGB565
      int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
      // Shadow: darken the liquid.
      int keep = 256 - ((s * SHADOW_DARKEN >> 8) * lv >> 8);
      r = r * keep >> 8; g = g * keep >> 8; b = b * keep >> 8;
      // Letters: blend toward white.
      int w = a * lv >> 8;  // 0..255
      r += (31 - r) * w >> 8; g += (63 - g) * w >> 8; b += (31 - b) * w >> 8;
      c = (uint16_t)((r << 11) | (g << 5) | b);
      row[i] = panelColor(c);
    }
  }
}
