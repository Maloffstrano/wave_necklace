// NameLabel: the liquid's name, shown near the USB-C edge (the bottom of the
// screen) for a moment after a swipe: pops in, stays, fades out. White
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
  // Allocates the masks (internal RAM). Call once in setup.
  bool begin();
  // Shows `text` from now: drawn into the masks once here.
  void show(const char *text);
  // Call once per frame before drawing: works out this frame's opacity.
  void update();
  // Lays the label over a strip (panel byte order), if it's showing.
  void compose(uint16_t *pixels, int16_t y0, int16_t rows) const;
  bool visible() const { return level_ > 0; }

 private:
  uint8_t *text_ = nullptr;    // letter coverage, 0 or 255
  uint8_t *shadow_ = nullptr;  // shadow strength, 0..255
  uint32_t shownMs_ = 0;
  int level_ = 0;              // 0..256 this frame
  int16_t used0_ = 0, used1_ = 0;  // rows of the box that have anything in them
};
