// NameLabel: the liquid's name, shown for a moment after a swipe near the
// bottom as the liquid sees it (the USB-C edge when upright; turned to stay
// level when the board is stood another way round): pops in, stays, fades out. White
// FreeSerif Italic letters with a soft dark shadow, laid over whatever the
// liquid is drawing; the liquid shows through around the letters.
#pragma once
#include <stdint.h>
#include <Arduino_GFX_Library.h>

// The label's font (FreeSerif Italic, sized for this board), also used for
// the power-on dedication.
const GFXfont &labelFont();

class NameLabel {
 public:
  // Allocates the masks (internal RAM if there's room). Call once in setup.
  bool begin();
  // Shows `text` from now: drawn into the masks once here, level with `down`
  // (a unit vector on the screen; (0, 1) = upright, USB-C down).
  void show(const char *text, float downX = 0, float downY = 1);
  // Call once per frame before drawing: works out this frame's opacity.
  void update();
  // Lays the label over a strip (panel byte order), if it's showing.
  void compose(uint16_t *pixels, int16_t y0, int16_t rows) const;
  bool visible() const { return level_ > 0; }

 private:
  // The label as drawn: turned, in a box (boxX_, boxY_, boxW_ x boxH_) on the screen.
  uint8_t *text_ = nullptr;    // letter coverage, 0..255
  uint8_t *shadow_ = nullptr;  // shadow strength, 0..255
  int16_t *span0_ = nullptr, *span1_ = nullptr;  // per row of the box: columns with anything in them
  int16_t boxX_ = 0, boxY_ = 0, boxW_ = 0, boxH_ = 0;
  uint32_t shownMs_ = 0;
  int level_ = 0;              // 0..256 this frame
  int16_t used0_ = 0, used1_ = 0;  // rows of the box that have anything in them
};
