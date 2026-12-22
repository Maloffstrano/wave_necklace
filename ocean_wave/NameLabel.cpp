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

// The label is drawn upright in a box (BOX_W x BOX_H), centred BOX_DIST below
// the screen's centre, then turned into place: level with the liquid, BOX_DIST
// towards its down.
static const int16_t BOX_W = (int16_t)(220 * SCALE), BOX_H = (int16_t)(50 * SCALE);
static const float BOX_DIST = HEIGHT / 2.0f - (40 * SCALE) - BOX_H / 2.0f;
// The turned box is at most this big (at 45 degrees, (W + H)^2 / 2), plus rounding.
static const int16_t MAX_SIDE = (int16_t)(BOX_W + BOX_H + 4);
static const size_t MAX_AREA = (size_t)(BOX_W + BOX_H) * (BOX_W + BOX_H) / 2 + 4 * (BOX_W + BOX_H) + 16;

static const uint32_t POP_MS = 150, HOLD_MS = 1000, FADE_MS = 500;
static const int SHADOW_R = 2;                      // blur radius, px
static const int SHADOW_DX = 1, SHADOW_DY = 2;      // offset down-right (as the label reads), px
static const int SHADOW_DARKEN = 170;               // at full shadow, keep (256 - this) / 256 of the liquid

const GFXfont &labelFont() { return FONT; }

static void *allocFast(size_t n) {
  void *p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return p ? p : heap_caps_malloc(n, MALLOC_CAP_8BIT);  // PSRAM if internal RAM is short
}

bool NameLabel::begin() {
  text_ = (uint8_t *)allocFast(MAX_AREA);
  shadow_ = (uint8_t *)allocFast(MAX_AREA);
  span0_ = (int16_t *)allocFast(MAX_SIDE * sizeof(int16_t));
  span1_ = (int16_t *)allocFast(MAX_SIDE * sizeof(int16_t));
  return text_ && shadow_ && span0_ && span1_;
}

// Bilinear samples of the two upright masks (BOX_W x BOX_H, with a 1 px
// border of zeros all round: (BOX_W + 2) x (BOX_H + 2)) at the same point,
// given in 1/256 px from the border's corner. The caller keeps it inside.
static inline void sample2(const uint8_t *a, const uint8_t *b, int x8, int y8, int &va, int &vb) {
  const int stride = BOX_W + 2;
  int x0 = x8 >> 8, y0 = y8 >> 8, fx = x8 & 255, fy = y8 & 255;
  int i = y0 * stride + x0;
  int w00 = (256 - fx) * (256 - fy), w10 = fx * (256 - fy), w01 = (256 - fx) * fy, w11 = fx * fy;
  va = (a[i] * w00 + a[i + 1] * w10 + a[i + stride] * w01 + a[i + stride + 1] * w11) >> 16;
  vb = (b[i] * w00 + b[i + 1] * w10 + b[i + stride] * w01 + b[i + stride + 1] * w11) >> 16;
}

void NameLabel::show(const char *s, float downX, float downY) {
  if (!text_) return;
  // The upright label first, in scratch masks with a 1 px border of zeros
  // (so turning needs no bounds checks). Internal RAM if there's room.
  const int ST = BOX_W + 2;  // stride
  size_t n = (size_t)ST * (BOX_H + 2);
  uint8_t *up = (uint8_t *)allocFast(n);
  uint8_t *upShadow = (uint8_t *)allocFast(n);
  uint16_t *tmp = (uint16_t *)heap_caps_malloc((size_t)BOX_W * BOX_H * 2, MALLOC_CAP_8BIT);
  if (up) memset(up, 0, n);
  if (upShadow) memset(upShadow, 0, n);
  if (!up || !upShadow || !tmp) {
    heap_caps_free(up); heap_caps_free(upShadow); heap_caps_free(tmp);
    return;
  }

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
        if (px >= 0 && px < BOX_W && py >= 0 && py < BOX_H) up[(py + 1) * ST + px + 1] = 255;
      }
    }
    x += g.xAdvance;
  }

  // Shadow: the letters blurred (box blur, separable) and moved down-right.
  static const int K = 2 * SHADOW_R + 1;
  for (int y = 0; y < BOX_H; y++) {
    for (int xx = 0; xx < BOX_W; xx++) {
      int sum = 0;
      for (int k = -SHADOW_R; k <= SHADOW_R; k++) {
        int sx = xx - SHADOW_DX + k;
        if (sx >= 0 && sx < BOX_W) sum += up[(y + 1) * ST + sx + 1];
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
      upShadow[(y + 1) * ST + xx + 1] = v > 255 ? 255 : v;
    }
  }
  heap_caps_free(tmp);

  // Turn it into place. right = down turned a quarter: down (0, 1) -> right (1, 0).
  float len = sqrtf(downX * downX + downY * downY);
  if (len < 0.01f) { downX = 0; downY = 1; len = 1; }
  float dx = downX / len, dy = downY / len, rx = dy, ry = -dx;
  // (whole pixels: upright, the samples then land exactly on the letters' pixels)
  float cx = roundf(WIDTH / 2.0f + dx * BOX_DIST), cy = roundf(HEIGHT / 2.0f + dy * BOX_DIST);
  float hx = BOX_W / 2.0f * fabsf(rx) + BOX_H / 2.0f * fabsf(dx);
  float hy = BOX_W / 2.0f * fabsf(ry) + BOX_H / 2.0f * fabsf(dy);
  boxW_ = 2 * (int16_t)ceilf(hx) + 2;
  boxH_ = 2 * (int16_t)ceilf(hy) + 2;
  if (boxW_ > MAX_SIDE) boxW_ = MAX_SIDE;
  if (boxH_ > MAX_SIDE) boxH_ = MAX_SIDE;
  while ((size_t)boxW_ * boxH_ > MAX_AREA) boxH_--;  // never (MAX_AREA covers every angle)
  boxX_ = (int16_t)lroundf(cx) - boxW_ / 2;
  boxY_ = (int16_t)lroundf(cy) - boxH_ / 2;
  used0_ = boxH_;
  used1_ = 0;
  // Where each pixel's centre falls in the bordered upright masks, in 1/256
  // px: stepping one pixel across adds (rx, dx), one row down adds (ry, dy).
  const int sxX = (int)lroundf(rx * 256), syX = (int)lroundf(dx * 256);
  const int maxX = BOX_W << 8, maxY = BOX_H << 8;  // samples stay inside the border
  for (int j = 0; j < boxH_; j++) {
    int16_t first = boxW_, last = -1;
    float ox = boxX_ + 0.5f - cx, oy = boxY_ + j + 0.5f - cy;  // the row's first pixel
    int x8 = (int)lroundf((ox * rx + oy * ry + BOX_W / 2.0f + 0.5f) * 256);  // +1 border, -0.5 centre
    int y8 = (int)lroundf((ox * dx + oy * dy + BOX_H / 2.0f + 0.5f) * 256);
    uint8_t *tRow = text_ + (size_t)j * boxW_, *sRow = shadow_ + (size_t)j * boxW_;
    for (int i = 0; i < boxW_; i++, x8 += sxX, y8 += syX) {
      int a = 0, sh = 0;
      if ((unsigned)x8 < (unsigned)maxX && (unsigned)y8 < (unsigned)maxY) {
        sample2(up, upShadow, x8, y8, a, sh);
        if (a | sh) {
          if (first == boxW_) first = i;
          last = i;
        }
      }
      tRow[i] = a;
      sRow[i] = sh;
    }
    span0_[j] = first;
    span1_[j] = last + 1;
    if (last >= 0) {
      if (j < used0_) used0_ = j;
      used1_ = j + 1;
    }
  }
  heap_caps_free(up);
  heap_caps_free(upShadow);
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
  int16_t top = boxY_ + used0_, bottom = boxY_ + used1_;
  int16_t r0 = top > y0 ? top : y0, r1 = bottom < y0 + rows ? bottom : y0 + rows;
  const int lv = level_;
  for (int16_t y = r0; y < r1; y++) {
    int j = y - boxY_;
    const uint8_t *tx = text_ + (size_t)j * boxW_;
    const uint8_t *sh = shadow_ + (size_t)j * boxW_;
    uint16_t *row = pixels + (size_t)(y - y0) * WIDTH + boxX_;
    for (int i = span0_[j], end = span1_[j]; i < end; i++) {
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
