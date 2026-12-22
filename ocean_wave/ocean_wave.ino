// Ocean wave necklace: water sloshing inside a round "fish bowl" display,
// driven by the motion sensor.
// Board: Waveshare ESP32-S3-Touch-LCD-1.85, later also the AMOLED-1.75 (via
// the NecklaceBoard library; the board selected for the build picks the code).
// Sizes below are in design pixels of the 360 px screen, scaled by SCALE (Scale.h).
//
// Screens (BOOT button toggles):
// - Wave: the necklace itself: water sloshing in the bowl (SideView.cpp).
// - Diagnostics: raw accel/gyro, gravity direction and frame timing.
//   A blue dot on the rim marks "down" (where the water will pool),
//   a white dot marks "up" (where the sky will be).
// Short PWR press: calm the water. Hold PWR for 2 s to power off (on battery).
// Face down: the screen goes dark until the necklace is picked up again.
// Flat and left alone for 30 s: rest (backlight fades out, drawing stops);
// a touch, a bump or picking it up wakes it.
// Flat face up: the top-down pool (PoolView.cpp); touch it to make ripples.
// Touch and hold (anywhere): the backlight drops to dimmest and ramps up
// toward full; release to keep that brightness. A quick tap is left free
// (in the pool it makes a ripple). Swipe right/left: water -> mercury ->
// lava -> honey and back (wraps). The brightness and material are remembered across power-off.

#include <NecklaceBoard.h>
#include "FreeSans12pt7b.h"
#include "SideView.h"
#include "PoolView.h"
#include "NameLabel.h"
#include "Scale.h"
#include <Preferences.h>

using namespace NecklaceBoard;

Arduino_GFX *panel = nullptr;     // the physical display (used only during setup)
Arduino_Canvas *hud = nullptr;    // full-screen text framebuffer for the diagnostics screen (PSRAM)
Arduino_Canvas *label = nullptr;  // small overlay for the wave screen's FPS label

const int16_t CX = WIDTH / 2;
const int16_t CY = HEIGHT / 2;
const int16_t RIM = (int16_t)(168 * SCALE);  // radius of the direction markers
const int16_t MARKER_R = (int16_t)(9 * SCALE);

// Mapping from sensor axes to screen axes (screen x = right, y = down),
// measured on each board.
#if NECKLACE_BOARD_AMOLED175
// AMOLED 1.75 (picture turned upright with USB-C down): gravity reads along
// sensor +Y when hanging upright.
float screenGravityX(const Motion &m) { return m.ax; }
float screenGravityY(const Motion &m) { return m.ay; }
#else
// LCD 1.85: with the USB-C port at the bottom, gravity reads along sensor
// +X, so the sensor is rotated 90 degrees from the screen.
float screenGravityX(const Motion &m) { return -m.ay; }
float screenGravityY(const Motion &m) { return m.ax; }
#endif

// Tilt of the screen away from vertical, in degrees:
// 0 = hanging upright, +90 = flat face up, -90 = flat face down.
// Measured: face down reads az = +1 g, so face up is az = -1 g.
float screenLeanDeg(const Motion &m) {
  float len = sqrtf(m.ax * m.ax + m.ay * m.ay + m.az * m.az);
  if (len < 0.2f) return 0;  // free fall or a bad reading: no meaningful answer
  float s = fminf(fmaxf(-m.az / len, -1.0f), 1.0f);
  return asinf(s) * 180.0f / PI;
}

// ---- Screens ----
enum class Screen { Wave, Diagnostics };
Screen screen = Screen::Wave;

// The two views of the water (see SideView.cpp and PoolView.cpp).
SideView water;
PoolView pool;

// ---- Settings remembered across power-off ----
// Stored in the ESP32's key-value store in flash (NVS). Flash wears with
// writes, so they're saved only when settled: brightness when the finger
// lifts after adjusting, the material when a swipe happens.
Preferences settings;

// ---- Material: water, mercury, lava or honey ----
// A swipe steps to the next or previous material; the change blends every
// setting (physics and colours) over MATERIAL_BLEND_S, so the fluid thickens
// or thins with its waves carrying on. Swiping again mid-blend starts a new
// blend from whatever is showing.
// New ones go at the end: the saved choice is an index into this list.
const Material *const MATERIALS[] = {&WATER, &MERCURY, &LAVA, &HONEY};
const char *const MATERIAL_NAMES[] = {"Water", "Mercury", "Lava", "Honey"};  // shown after a swipe
NameLabel nameLabel;
const int MATERIAL_COUNT = sizeof(MATERIALS) / sizeof(MATERIALS[0]);
const float MATERIAL_BLEND_S = 1.5f;
int materialIndex = 0;        // the chosen material
Material blendFrom = WATER;   // what the current blend started from
Material showing = WATER;     // what's on screen now
float blendProgress = 1;      // 0..1; 1 = arrived

void applyMaterial(const Material &m) {
  showing = m;
  water.setMaterial(m);
  pool.setMaterial(m);
}

void chooseMaterial(int index, bool instant) {
  materialIndex = (index + MATERIAL_COUNT) % MATERIAL_COUNT;
  blendFrom = showing;
  blendProgress = instant ? 1 : 0;
  if (instant) applyMaterial(*MATERIALS[materialIndex]);
}

void updateMaterial(float dt) {
  if (blendProgress >= 1) return;
  blendProgress = fminf(blendProgress + dt / MATERIAL_BLEND_S, 1.0f);
  float t = blendProgress * blendProgress * (3 - 2 * blendProgress);  // smoothstep: eases in and out
  applyMaterial(Material::mix(blendFrom, *MATERIALS[materialIndex], t));
}

// ---- Orientation ----
// Lean averaged over about half a second, so a quick swing or a bump doesn't
// flip the mode. Face down (lean near -90) blanks the screen; it takes a clear
// lift to wake it, so it doesn't flicker on and off at the threshold.
const float LEAN_SMOOTHING = 0.5f;    // s
const float FACE_DOWN_ENTER = -70.0f; // degrees: blank below this...
const float FACE_DOWN_EXIT = -50.0f;  // ...and wake above this
const float POOL_ENTER = 80.0f;       // degrees: flat enough for the top-down pool...
const float POOL_EXIT = 72.0f;        // ...and back to the side view below this
float leanSmoothed = 0;
bool faceDown = false;
bool poolMode = false;

// Brightness by touch and hold. The ramp is exponential (each step
// multiplies the brightness), which is how the eye judges it; a linear ramp
// would look "already bright" after the first moment. The dimmest suits a dark room.
const uint32_t DIM_HOLD_MS = 600;     // hold this long to start adjusting (drops to dimmest)
const uint32_t DIM_PAUSE_MS = 800;    // then stay at dimmest this long, so it's easy to pick
const float DIM_RAMP_S = 2.5f;        // dimmest -> full
const uint16_t BRIGHTNESS_MIN = BACKLIGHT_MIN;  // per board (the LCD's 10/1024 suits a dark room)
uint16_t brightness = BACKLIGHT_MAX;  // the chosen brightness

// ---- Rest ----
// Lying flat with nothing happening: fade the backlight out and stop drawing,
// which saves most of the power. Only in the pool (flat), never on the
// diagnostics screen.
const uint32_t REST_AFTER_MS = 30000; // idle this long...
const uint32_t REST_FADE_MS = 3000;   // ...then fade out over this
const uint32_t WAKE_FADE_MS = 300;    // fade back in on waking
const float REST_JOLT = 0.08f;        // g: a bump bigger than this counts as activity (typing nearby is ~0.07)
uint32_t lastActivityMs = 0;
bool deskMode = false;  // on USB power (updatePower): drips, the odd slosh, and no rest (no battery to save)
uint32_t wakeMs = 0;
uint32_t wakeFadeMs = WAKE_FADE_MS;   // the current fade-in (longer after the dedication)
bool resting = false;

// The one place the backlight is set: the chosen brightness, scaled by the
// rest and wake fades, off when face down or resting.
void updateBacklight() {
  static int32_t current = -1;
  uint32_t now = millis();
  float level = brightness;
  if (faceDown || resting) {
    level = 0;
  } else {
    uint32_t idle = now - lastActivityMs;
    if (idle > REST_AFTER_MS) level *= 1.0f - fminf((float)(idle - REST_AFTER_MS) / REST_FADE_MS, 1.0f);
    uint32_t awake = now - wakeMs;
    if (awake < wakeFadeMs) level *= (float)awake / wakeFadeMs;
  }
  int32_t duty = (int32_t)(level + 0.5f);
  if (duty == 0 && level > 0) duty = 1;  // never "off" by rounding while it's meant to be on
  if (duty != current) {
    setBacklight((uint16_t)duty);
    current = duty;
  }
}

// Called every frame: keeps track of activity, and enters or leaves rest.
void updateRest(float jolt, bool touched) {
  uint32_t now = millis();
  bool active = touched || jolt > REST_JOLT || !poolMode || screen == Screen::Diagnostics || deskMode;
  if (active) {
    if (resting) {
      resting = false;
      wakeMs = now;  // fade back in
      wakeFadeMs = WAKE_FADE_MS;
    }
    lastActivityMs = now;
  } else if (!resting && now - lastActivityMs > REST_AFTER_MS + REST_FADE_MS) {
    resting = true;
  }
}

void updateOrientation(const Motion &m, float dt) {
  float a = 1.0f - expf(-dt / LEAN_SMOOTHING);
  leanSmoothed += (screenLeanDeg(m) - leanSmoothed) * a;
  if (!faceDown && leanSmoothed < FACE_DOWN_ENTER) {
    faceDown = true;
    setBacklight(0);  // straight off, before the screen is cleared
    clearScreen(RGB565_BLACK);
  } else if (faceDown && leanSmoothed > FACE_DOWN_EXIT) {
    faceDown = false;
    wakeMs = millis();  // fade back in
    wakeFadeMs = WAKE_FADE_MS;
  }
  if (!poolMode && leanSmoothed > POOL_ENTER) {
    poolMode = true;
    pool.reset();  // fresh, calm water (the side view's was nearly still at this lean)
    pool.setDown(water.downX(), water.downY());  // carry on the side view's colours
  }
  else if (poolMode && leanSmoothed < POOL_EXIT) {
    poolMode = false;
    water.setDown(pool.downX(), pool.downY());  // start where the pool's light area was
  }
}

// ---- Buttons ----
Button bootButton(PIN_BTN_BOOT);
Button pwrButton(PIN_BTN_PWR);
const uint32_t POWER_OFF_HOLD_MS = 2000;

// ---- Timing ----
uint32_t drawUs = 0, flushUs = 0, frameUs = 0;
uint32_t renderCpuUs = 0;  // wave screen: CPU time spent inside the strip renderer
float fpsSmoothed = 0;
float peakJoltShown = 0;  // diagnostics: biggest jolt recently (decays)

// ---- Power (battery level, charging) ----
PowerStatus power;  // refreshed once a second

// Shows a label, level with the liquid (it turns with a board stood sideways).
void showLabel(const char *text) {
  if (poolMode) nameLabel.show(text, pool.downX(), pool.downY());
  else nameLabel.show(text, water.downX(), water.downY());
}

void updatePower() {
  static uint32_t last = 0;
  if (last && millis() - last < 1000) return;
  last = millis();
  bool hadUsb = power.usb, first = !power.known;
  power = readPower();
  // Plugged in or unplugged (with a battery): say so, like a liquid's name.
  if (!first && power.known && power.battery && power.usb != hadUsb) {
    char buf[24];
    if (power.usb) snprintf(buf, sizeof(buf), power.charged ? "Full" : "Charging %d%%", power.percent);
    else snprintf(buf, sizeof(buf), "Battery %d%%", power.percent);
    showLabel(buf);
  }
  // Desk mode while on USB power (charging or full): drips and the odd slosh.
  deskMode = power.known && power.usb;
  water.setDeskMode(deskMode);
  pool.setDeskMode(deskMode);
}

// e.g. "battery 87%  3.98 V  charging"
void describePower(char *buf, size_t n) {
  if (!power.known) snprintf(buf, n, "battery: not measured");
  else if (!power.battery) snprintf(buf, n, "no battery%s", power.usb ? "  (USB)" : "");
  else snprintf(buf, n, "battery %d%%  %.2f V%s", power.percent, power.millivolts / 1000.0f,
                power.charged ? "  full" : power.charging ? "  charging" : power.usb ? "  USB" : "");
}

// ============================================================================
// Diagnostics screen: text drawn with Arduino_GFX into a PSRAM canvas, then
// sent through the fast strip pipeline (copy + byte swap per strip).
// ============================================================================

// Which software is on the board: build date and git commit (5 characters,
// "+" = built with uncommitted changes), written by tools/build.sh. A build
// from the Arduino IDE has no build_info.h: it shows the compile date
// (__DATE__, "Mmm dd yyyy") and "IDE".
#if __has_include("build_info.h")
#include "build_info.h"
#endif

const char *buildLabel() {
  static char out[24];
  if (!out[0]) {
#ifdef BUILD_SHA
    snprintf(out, sizeof(out), "%s %s", BUILD_DATE, BUILD_SHA);
#else
    const char *d = __DATE__;
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char mon[4] = {d[0], d[1], d[2], 0};
    int month = (int)((strstr(months, mon) - months) / 3 + 1);
    int day = (d[4] == ' ' ? 0 : d[4] - '0') * 10 + (d[5] - '0');
    snprintf(out, sizeof(out), "%.4s-%02d-%02d IDE", d + 7, month, day);
#endif
  }
  return out;
}

void drawHud(const Motion &m, bool motionOk) {
  hud->setFont(&FreeSans12pt7b);
  hud->setTextColor(RGB565_WHITE);

  const int16_t left = CX - 110;
  int16_t y = CY - 95;
  const int16_t line = 28;
  char buf[48];

  if (!motionOk) {
    hud->setCursor(left, y);
    hud->print("IMU not responding");
    y += line;
  } else {
    snprintf(buf, sizeof(buf), "ax %+.2f   gx %+6.1f", m.ax, m.gx);
    hud->setCursor(left, y); hud->print(buf); y += line;
    snprintf(buf, sizeof(buf), "ay %+.2f   gy %+6.1f", m.ay, m.gy);
    hud->setCursor(left, y); hud->print(buf); y += line;
    snprintf(buf, sizeof(buf), "az %+.2f   gz %+6.1f", m.az, m.gz);
    hud->setCursor(left, y); hud->print(buf); y += line;

    float gx = screenGravityX(m), gy = screenGravityY(m);
    float rollDeg = atan2f(gx, gy) * 180.0f / PI;  // rotation in the screen plane, 0 = USB down
    float leanDeg = screenLeanDeg(m);
    snprintf(buf, sizeof(buf), "roll %+4.0f  lean %+3.0f (%+3.0f)", rollDeg, leanDeg, leanSmoothed);
    hud->setCursor(left, y); hud->print(buf); y += line;
    snprintf(buf, sizeof(buf), "jolt %.2f g  %s", peakJoltShown, poolMode ? "pool" : "side");
    hud->setCursor(left, y); hud->print(buf); y += line;
    describePower(buf, sizeof(buf));
    hud->setCursor(left, y); hud->print(buf); y += line;
  }

  y += 8;
  hud->setTextColor(RGB565_YELLOW);
  snprintf(buf, sizeof(buf), "%.1f fps  (%.1f ms)", fpsSmoothed, frameUs / 1000.0f);
  hud->setCursor(left, y); hud->print(buf); y += line;
  snprintf(buf, sizeof(buf), "draw %.1f  flush %.1f ms", drawUs / 1000.0f, flushUs / 1000.0f);
  hud->setCursor(left, y); hud->print(buf); y += line;

  hud->setTextColor(RGB565_LIGHTGREY);
  hud->setCursor(left, y); hud->print(buildLabel());
}

void drawDirectionMarkers(const Motion &m) {
  float gx = screenGravityX(m), gy = screenGravityY(m);
  float len = sqrtf(gx * gx + gy * gy);
  if (len < 0.15f) return;  // screen nearly flat: no clear "down"
  gx /= len;
  gy /= len;
  hud->fillCircle(CX + gx * RIM, CY + gy * RIM, MARKER_R, RGB565_BLUE);   // down: water
  hud->fillCircle(CX - gx * RIM, CY - gy * RIM, MARKER_R, RGB565_WHITE);  // up: sky
}

// Copies rows from the canvas into a strip, swapping to the panel's byte order.
void copyCanvasStrip(uint16_t *pixels, int16_t y0, int16_t rows, void *ctx) {
  const uint16_t *src = static_cast<Arduino_Canvas *>(ctx)->getFramebuffer() + (size_t)y0 * WIDTH;
  for (size_t i = 0, n = (size_t)rows * WIDTH; i < n; i++) pixels[i] = panelColor(src[i]);
}

void diagnosticsFrame(const Motion &m, bool motionOk, uint32_t t0) {
  hud->fillScreen(RGB565_BLACK);
  drawDirectionMarkers(m);
  drawHud(m, motionOk);
  uint32_t t1 = micros();
  drawFrame(copyCanvasStrip, hud);
  uint32_t t2 = micros();
  drawUs = t1 - t0;
  flushUs = t2 - t1;
}

// ============================================================================
// Wave screen: the sloshing side view (SideView.cpp), rendered straight into
// the DMA strips, with a small FPS label laid over it.
// ============================================================================

const int16_t LABEL_W = 230, LABEL_H = 26;  // fits inside the circle at this height
const int16_t LABEL_X = CX - LABEL_W / 2, LABEL_Y = HEIGHT - (int16_t)(70 * SCALE);
bool showFpsLabel = false;  // FPS/render overlay on the wave screen (the diagnostics screen always shows timing)

void renderWaveStrip(uint16_t *pixels, int16_t y0, int16_t rows, void *) {
  uint32_t start = micros();
  if (poolMode) PoolView::renderStrip(pixels, y0, rows, &pool);
  else SideView::renderStrip(pixels, y0, rows, &water);
  if (showFpsLabel && y0 < LABEL_Y + LABEL_H && y0 + rows > LABEL_Y) {
    const uint16_t *labelPx = label->getFramebuffer();
    for (int16_t r = 0; r < rows; r++) {
      int16_t y = y0 + r;
      if (y < LABEL_Y || y >= LABEL_Y + LABEL_H) continue;
      const uint16_t *src = labelPx + (size_t)(y - LABEL_Y) * LABEL_W;
      uint16_t *row = pixels + (size_t)r * WIDTH + LABEL_X;
      for (int16_t i = 0; i < LABEL_W; i++) {
        if (src[i]) row[i] = panelColor(src[i]);
      }
    }
  }
  nameLabel.compose(pixels, y0, rows);
  renderCpuUs += micros() - start;
}

void updateFpsLabel() {
  static uint32_t lastLabel = 0;
  if (millis() - lastLabel < 250) return;  // 4 updates a second is plenty
  lastLabel = millis();
  char buf[40];
  label->fillScreen(RGB565_BLACK);
  label->setFont(&FreeSans12pt7b);
  label->setTextColor(RGB565_YELLOW);
  int16_t x = 4;
  // render = CPU time spent drawing this frame's pixels (not waiting on DMA)
  snprintf(buf, sizeof(buf), "%.0f fps  render %.1fms", fpsSmoothed, renderCpuUs / 1000.0f);
  label->setCursor(x, LABEL_H - 7);
  label->print(buf);
}

void waveFrame(const Motion &m, bool motionOk, float jolt, uint32_t t0) {
  static uint32_t lastUpdate = 0;
  float dt = lastUpdate ? (t0 - lastUpdate) / 1e6f : 0.0f;
  lastUpdate = t0;
  water.setLean(leanSmoothed);
  if (poolMode) {
    int16_t tx, ty;
    if (touchDown(tx, ty)) pool.touch(tx, ty);
    else pool.release();
    pool.update(dt, jolt, screenGravityX(m), screenGravityY(m));
  } else if (motionOk) {
    water.update(screenGravityX(m), screenGravityY(m), dt, jolt);
  }
  if (showFpsLabel) updateFpsLabel();
  nameLabel.update();

  uint32_t t1 = micros();
  renderCpuUs = 0;
  drawFrame(renderWaveStrip);
  uint32_t t2 = micros();
  drawUs = t1 - t0;
  flushUs = t2 - t1;  // render + send, overlapped
}

// ============================================================================
// Touch: read once per frame. In the pool a finger makes ripples; elsewhere a
// tap (finger landing) steps the backlight.
// ============================================================================

// Swipe: the finger travels this far sideways (mostly sideways) soon after
// landing. "Sideways" is level as the liquid sees it (at right angles to its
// smoothed down), not the screen's own x: a board stood with the USB-C to one
// side (on a desk stand) still swipes left/right. A finger that moves at all can't start dimming, so the two
// gestures never clash.
const int16_t SWIPE_PX = (int16_t)(80 * SCALE);
const uint32_t SWIPE_MS = 600;
const int16_t STILL_PX = (int16_t)(25 * SCALE);  // moved further than this: not a hold

bool fingerDown = false;
int16_t fingerX = 0, fingerY = 0;
int16_t fingerStartX = 0, fingerStartY = 0;
uint32_t fingerDownMs = 0;
bool fingerMoved = false, fingerSwiped = false;
bool fingerDimming = false;  // this touch is adjusting the brightness

void readFinger() {
  bool was = fingerDown;
  fingerDown = readTouch(fingerX, fingerY);
  if (!fingerDown) {
    if (was && fingerDimming) settings.putUShort("brightness", brightness);  // released: keep it
    fingerDimming = false;
    return;
  }
  uint32_t now = millis();
  if (!was) {
    fingerDownMs = now;
    fingerStartX = fingerX;
    fingerStartY = fingerY;
    fingerMoved = fingerSwiped = false;
  }
  uint32_t held = now - fingerDownMs;
  int16_t dx = fingerX - fingerStartX, dy = fingerY - fingerStartY;
  if (abs(dx) > STILL_PX || abs(dy) > STILL_PX) fingerMoved = true;
  // Along level (right = down turned a quarter: down (0, 1) gives right (1, 0)) and along down.
  float downX = poolMode ? pool.downX() : water.downX(), downY = poolMode ? pool.downY() : water.downY();
  float along = dx * downY - dy * downX, across = dx * downX + dy * downY;
  if (!fingerSwiped && held < SWIPE_MS && fabsf(along) > SWIPE_PX && fabsf(along) > 2 * fabsf(across)) {
    fingerSwiped = true;
    chooseMaterial(materialIndex + (along > 0 ? 1 : -1), false);  // right: next, left: previous
    showLabel(MATERIAL_NAMES[materialIndex]);
    settings.putUChar("material", materialIndex);
  }
  if (fingerMoved || held < DIM_HOLD_MS) return;
  fingerDimming = true;
  // Adjusting: dimmest for DIM_PAUSE_MS, then ramp to full over DIM_RAMP_S.
  uint32_t ramp = held - DIM_HOLD_MS;
  float t = ramp < DIM_PAUSE_MS ? 0.0f : fminf((ramp - DIM_PAUSE_MS) / 1000.0f / DIM_RAMP_S, 1.0f);
  brightness = (uint16_t)(BRIGHTNESS_MIN * powf((float)BACKLIGHT_MAX / BRIGHTNESS_MIN, t) + 0.5f);
}

bool touchDown(int16_t &x, int16_t &y) {
  x = fingerX;
  y = fingerY;
  return fingerDown;
}

void handleButtons() {
  if (bootButton.pressed()) {
    screen = (screen == Screen::Wave) ? Screen::Diagnostics : Screen::Wave;
  }
  if (pwrButton.pressed()) water.reset();  // calm the water
  if (pwrButton.heldFor(POWER_OFF_HOLD_MS)) {
    clearScreen(RGB565_BLACK);
    powerOff();  // on USB power the board keeps running; the screen just goes dark
    Serial.println("Power off requested");
  }
}

// ============================================================================
// Power-on dedication: a personal line, typed out letter by letter on black
// at full brightness, held, then faded out before the liquid fades in. Only when
// the board is switched on (not after a flash or a crash), and only if this
// board has one: it's saved in its settings by tools/build.sh FOR=... (the
// texts are kept out of git). A tap skips it.
// ============================================================================

const uint32_t INTRO_CHAR_MS = 250;      // typewriter: one more character this often...
const uint32_t INTRO_SPACE_MS = 125;     // ...and a space twice as fast (a whole step felt slow)
const uint32_t INTRO_HOLD_MS = 5000;     // after the last character
const uint32_t INTRO_FADE_OUT_MS = 800;  // text to black
const uint32_t INTRO_FADE_IN_MS = 1200;  // black to the liquid at the saved brightness
const float INTRO_LINE_WIDTH = 0.72f;    // of the screen: lines fit the round screen

// Width of a string in the label font, px.
int16_t textWidth(const GFXfont &f, const char *s, int len) {
  int16_t w = 0;
  for (int i = 0; i < len; i++) {
    if (s[i] >= f.first && s[i] <= f.last) w += f.glyph[s[i] - f.first].xAdvance;
  }
  return w;
}

// Draws the text's first `shown` characters, wrapped (whole words) and centred.
void drawIntro(const String &text, int shown) {
  const GFXfont &f = labelFont();
  const int16_t maxW = (int16_t)(WIDTH * INTRO_LINE_WIDTH);
  const int16_t spaceW = f.glyph[' ' - f.first].xAdvance;
  // Split into words and wrap greedily into lines.
  const int MAX_WORDS = 32, MAX_LINES = 8;
  int start[MAX_WORDS], len[MAX_WORDS], lineOf[MAX_WORDS];
  int16_t lineW[MAX_LINES] = {0};
  int words = 0, lines = 0;
  const char *s = text.c_str();
  for (int i = 0; s[i] && words < MAX_WORDS;) {
    while (s[i] == ' ') i++;
    if (!s[i]) break;
    int j = i;
    while (s[j] && s[j] != ' ') j++;
    int16_t w = textWidth(f, s + i, j - i);
    if (lines == 0 || (lineW[lines - 1] + spaceW + w > maxW && lines < MAX_LINES)) {
      lines++;
      lineW[lines - 1] = w;
    } else {
      lineW[lines - 1] += spaceW + w;
    }
    start[words] = i; len[words] = j - i; lineOf[words] = lines - 1;
    words++;
    i = j;
  }
  // Lines centred on the screen as a block; each line centred across.
  const int16_t lineH = f.yAdvance;
  const int16_t ascent = (int16_t)(lineH * 0.7f);
  int16_t top = CY - lines * lineH / 2;
  hud->fillScreen(RGB565_BLACK);
  hud->setFont(&f);
  hud->setTextColor(RGB565_WHITE);
  int16_t x = 0;
  for (int k = 0; k < words && start[k] < shown; k++) {
    if (k == 0 || lineOf[k] != lineOf[k - 1]) x = CX - lineW[lineOf[k]] / 2;
    hud->setCursor(x, top + lineOf[k] * lineH + ascent);
    for (int c = 0; c < len[k] && start[k] + c < shown; c++) hud->print(s[start[k] + c]);
    x += textWidth(f, s + start[k], len[k]) + spaceW;
  }
}

// The dedication turned to match the board (stood sideways on a desk, say):
// the upright text in `hud`, sampled turned about the centre so that its down
// is (introDx, introDy). Letters get smooth edges from the sampling.
float introDx = 0, introDy = 1;
void copyTurnedStrip(uint16_t *pixels, int16_t y0, int16_t rows, void *ctx) {
  const uint16_t *fb = static_cast<Arduino_Canvas *>(ctx)->getFramebuffer();
  const float rx = introDy, ry = -introDx, dx = introDx, dy = introDy;  // right = down turned a quarter
  const float half = WIDTH / 2.0f - 0.5f;
  auto on = [&](int x, int y) -> int {
    return (x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT || !fb[y * WIDTH + x]) ? 0 : 256;
  };
  for (int16_t r = 0; r < rows; r++) {
    float oy = y0 + r - half, ox = -half;
    float sx = ox * rx + oy * ry + half, sy = ox * dx + oy * dy + half;  // where this row starts in the text
    uint16_t *out = pixels + (size_t)r * WIDTH;
    for (int16_t x = 0; x < WIDTH; x++, sx += rx, sy += dx) {
      int x0 = (int)floorf(sx), yy = (int)floorf(sy);
      int fx = (int)((sx - x0) * 256), fy = (int)((sy - yy) * 256);
      int top = on(x0, yy) * (256 - fx) + on(x0 + 1, yy) * fx;
      int bot = on(x0, yy + 1) * (256 - fx) + on(x0 + 1, yy + 1) * fx;
      int v = (top * (256 - fy) + bot * fy) >> 16;  // 0..256
      if (v > 255) v = 255;
      out[x] = panelColor((uint16_t)(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3)));
    }
  }
}

// Waits until `until` (millis), or a tap. Returns true if tapped.
bool introWait(uint32_t until) {
  int16_t x, y;
  while ((int32_t)(millis() - until) < 0) {
    if (readTouch(x, y)) return true;
    delay(10);
  }
  return false;
}

void playIntro(const String &text) {
  // Which way is down? Lying flat there's no telling: upright, as on the bench.
  delay(100);  // a few IMU readings
  Motion m;
  float jolt;
  bool turned = false;
  if (latestMotion(m, jolt)) {
    float gx = screenGravityX(m), gy = screenGravityY(m), g = sqrtf(gx * gx + gy * gy);
    if (g > 0.5f) {
      introDx = gx / g;
      introDy = gy / g;
      turned = fabsf(introDx) > 0.02f || introDy < 0;  // more than ~1 degree off upright
    }
  }
  StripRenderer copy = turned ? copyTurnedStrip : copyCanvasStrip;
  NecklaceBoard::setBacklight(BACKLIGHT_MAX);  // full brightness: it's not for the opera
  bool skipped = false;
  int chars = text.length();
  while (chars > 0 && text[chars - 1] == ' ') chars--;
  uint32_t t = millis();
  for (int shown = 1; shown <= chars && !skipped; shown++) {
    drawIntro(text, shown);
    drawFrame(copy, hud);
    t += text[shown - 1] == ' ' ? INTRO_SPACE_MS : INTRO_CHAR_MS;
    skipped = introWait(t);
  }
  if (!skipped) introWait(millis() + INTRO_HOLD_MS);
  // Fade out by brightness (no redrawing): a curve, so the end isn't abrupt.
  uint32_t fadeMs = skipped ? INTRO_FADE_OUT_MS / 3 : INTRO_FADE_OUT_MS;
  uint32_t f0 = millis();
  for (uint32_t e; (e = millis() - f0) < fadeMs; delay(15)) {
    float k = 1.0f - (float)e / fadeMs;
    NecklaceBoard::setBacklight((uint16_t)(BACKLIGHT_MAX * k * k));
  }
  NecklaceBoard::setBacklight(0);
  clearScreen(RGB565_BLACK);
  // The liquid fades in through updateBacklight(), like waking from rest.
  wakeMs = millis();
  wakeFadeMs = INTRO_FADE_IN_MS;
  lastActivityMs = millis();
}

void setup() {
  Serial.begin(115200);

  panel = NecklaceBoard::begin();
  if (!panel) {
    while (true) delay(1000);
  }

  hud = new Arduino_Canvas(WIDTH, HEIGHT, nullptr);
  label = new Arduino_Canvas(LABEL_W, LABEL_H, nullptr);
  if (!hud->begin(GFX_SKIP_OUTPUT_BEGIN) || !label->begin(GFX_SKIP_OUTPUT_BEGIN)) {
    Serial.println("Canvas allocation failed");
    while (true) delay(1000);
  }
  water.begin();  // first: their tables need the fast internal RAM
  pool.begin();
  if (!nameLabel.begin()) Serial.println("Name label allocation failed (no labels)");

  // Remembered settings (defaults on first boot: water, full brightness).
  settings.begin("necklace", false);
  brightness = settings.getUShort("brightness", BACKLIGHT_MAX);
  if (brightness < BRIGHTNESS_MIN || brightness > BACKLIGHT_MAX) brightness = BACKLIGHT_MAX;
  // (Before mercury existed only a "lava" flag was saved: index 2 = lava.)
  int saved = settings.getUChar("material", settings.getBool("lava", false) ? 2 : 0);
  if (saved >= MATERIAL_COUNT) saved = 0;
  chooseMaterial(saved, true);  // straight there, no blend at boot
  // A PWR press used to switch to an older water model, saved as "bowl": clear it.
  if (settings.isKey("bowl")) settings.remove("bowl");

  // This board's dedication: set (or cleared) by a build with FOR=..., kept after that.
#ifdef DEDICATION
  if (settings.getString("dedication", "") != DEDICATION) {
    if (DEDICATION[0]) settings.putString("dedication", DEDICATION);
    else settings.remove("dedication");
  }
#endif
  String dedication = settings.getString("dedication", "");
  esp_reset_reason_t reason = esp_reset_reason();
  Serial.printf("Reset reason %d, dedication %s\n", (int)reason, dedication.length() ? "set" : "none");

  bootButton.begin();
  pwrButton.begin();
  startMotionTask();  // reads the IMU at 250 Hz on core 0

  if (dedication.length() && reason == ESP_RST_POWERON) {
    playIntro(dedication);  // ends dark; the liquid fades in
  } else {
    NecklaceBoard::setBacklight(brightness);
  }
}

void loop() {
  static uint32_t lastFrameStart = 0;  // 0 = no previous frame yet
  static uint32_t lastLog = 0;
  uint32_t t0 = micros();

  handleButtons();
  readFinger();
  updatePower();

  Motion m = {};
  float jolt = 0;
  bool motionOk = latestMotion(m, jolt);
  if (jolt > peakJoltShown) peakJoltShown = jolt;

  static uint32_t lastOrientation = 0;
  float loopDt = lastOrientation ? (t0 - lastOrientation) / 1e6f : 0.0f;
  if (motionOk) updateOrientation(m, loopDt);
  lastOrientation = t0;
  updateMaterial(fminf(loopDt, 0.1f));

  updateRest(jolt, fingerDown);
  updateBacklight();

  if (faceDown || resting) {
    // Dark and idle: skip drawing, check the sensor and touch ~20 times a
    // second. The water simply resumes when the necklace wakes.
    lastFrameStart = 0;  // don't count the pause in the FPS
    delay(50);
    return;
  }

  if (screen == Screen::Diagnostics) {
    diagnosticsFrame(m, motionOk, t0);
  } else {
    waveFrame(m, motionOk, jolt, t0);
  }

  peakJoltShown *= 0.97f;  // let the diagnostics readout fade over about a second

  if (lastFrameStart != 0) {  // the first frame has no interval to measure
    frameUs = t0 - lastFrameStart;
    float fps = 1e6f / frameUs;
    fpsSmoothed = fpsSmoothed == 0 ? fps : fpsSmoothed * 0.9f + fps * 0.1f;
  }
  lastFrameStart = t0;

  if (millis() - lastLog >= 500) {
    lastLog = millis();
    char pw[48];
    describePower(pw, sizeof(pw));
    Serial.printf("%s | %.1f fps  draw %.1f  flush %.1f  render-cpu %.1f ms  brightness %u/%u  %s\n",
                  screen == Screen::Wave ? "wave" : "diag", fpsSmoothed,
                  drawUs / 1000.0f, flushUs / 1000.0f, renderCpuUs / 1000.0f,
                  brightness, BACKLIGHT_MAX, pw);
  }
}
