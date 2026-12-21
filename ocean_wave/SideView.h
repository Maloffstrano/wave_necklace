// Side view of the "fish bowl": water sloshing in the lower part of the
// round display, with its surface kept level relative to gravity.
//
// Physics: linearized 1D shallow-water equations on a staggered grid.
//   - N cells across the bowl hold the surface height h (pixels, relative to the rest level)
//   - N+1 faces between them hold the horizontal flow velocity q (0 at both walls)
//   - each substep: q += dt * (-G * dh/du + a_side) - damping
//                   h -= dt * DEPTH * dq/du
// This conserves the water volume exactly, carries waves at c = sqrt(G * DEPTH)
// that reflect off the walls, and a steady sideways push settles into a tilted
// surface, which is what sloshing is.
//
// The water is drawn in a frame aligned with *smoothed* gravity. The raw
// accelerometer direction minus the smoothed one is the sideways push
// (a_side): rotate or jolt the necklace and the water sloshes, then settles.
#pragma once
#include <NecklaceBoard.h>
#include "Material.h"
#include "Scale.h"

class SideView {
 public:
  void begin();

  // The fluid: physics, splashes, curl, foam and colours (Material.h).
  // Rebuilds the colour tables, so it can be called every frame while
  // blending between materials.
  void setMaterial(const Material &m);

  // Calm water: clears all waves and foam.
  void reset();

  // gx, gy: gravity in screen coordinates (x right, y down), in g, raw from
  // the accelerometer. dt: seconds since the last update. jolt: the biggest
  // sudden change in acceleration since the last update, in g (any direction).
  void update(float gx, float gy, float dt, float jolt = 0);

  // Desk mode (on USB power, e.g. in a stand): drips fall from the top of
  // the bowl now and then, and every so often the water gets a gentle push,
  // so it stays alive without being touched.
  void setDeskMode(bool on) { desk_ = on; }

  // Lean of the screen away from vertical, in degrees (smoothed): leaning
  // back raises the water level, as if looking into the bowl from above.
  void setLean(float leanDeg);

  // NecklaceBoard::StripRenderer: pass the SideView as ctx.
  static void renderStrip(uint16_t *pixels, int16_t y0, int16_t rows, void *ctx);

  // Start from this "down" direction (screen coordinates), e.g. the pool's
  // when switching back, so the colours carry on seamlessly.
  void setDown(float x, float y);

  // Smoothed "down" direction in screen coordinates (unit vector).
  float downX() const { return downX_; }
  float downY() const { return downY_; }

 private:
  // The physics and particles work in design pixels (Scale.h); only the
  // render tables, particle dots and the circle mask are in screen pixels.
  static constexpr int N = 91;            // physics cells across the bowl
  static constexpr float RADIUS = DESIGN_WIDTH / 2;  // bowl radius, design px (180)
  static constexpr float DX = 2 * RADIUS / (N - 1);  // 4 px between cells
  static constexpr float SCREEN_R = NecklaceBoard::WIDTH / 2.0f;  // bowl radius on screen, px

  void stepBowl(float dt, float aSide);
  void syncBowl();                      // bowl state -> h_ and q_ (used by everything else)
  void fillBowl();                      // keep the bowl's volume at the current level
  void kickFlow(int face, float dv);    // add flow speed at a face, in either model
  void splash(float jolt);

  // ---- Spray and curl particles (see SideView.cpp) ----
  float surfaceAt(float u) const;  // surface height (v, px) at position u across the bowl
  void emit(float u, float v, float vu, float vv, uint8_t kind, float life, float vol = 0);
  void returnWater(float u, float vol);  // bowl model: a piece's water rejoins the body
  void emitBowlCurl(int side, float dt); // bowl model: water climbing past the equator
  void emitCrestSpray(float dt);
  void consumeWallFoam(int side);  // a forming curl sweeps up the foam at its wall
  void updateParticles(float dt);
  void prepareParticles();
  void drawParticles(uint16_t *pixels, int16_t y0, int16_t rows) const;
  void updateFoam(float dt);
  void prepareRender();
  void render(uint16_t *pixels, int16_t y0, int16_t rows) const;

  Material m_ = WATER;  // the fluid
  float gBowl_ = 0;     // the bowl model's gravity (waveSpeed at the centre at rest)

  // Bowl model state: one column of water per cell, standing on the round floor.
  float bed_[N] = {};   // floor height at each cell (the circle), px
  float dep_[N] = {};   // water depth above the floor, px (0 = dry)
  float mom_[N] = {};   // momentum: depth * flow speed
  float curlWater_[2] = {};  // overflow waiting to leave as curl pieces (left, right), px^2
  float curlSpeed_[2] = {};  // launch speed for that water, px/s
  float edgeV_[2] = {};      // where the water's edge was on each wall last frame (v, px)
  float climb_[2] = {};      // how fast the edge is climbing the wall, px/s

  // Simulation state
  float h_[N] = {};        // surface height per cell, px above the rest level
  float q_[N + 1] = {};    // flow velocity at faces between cells, px/s
  float foam_[N] = {};     // foam amount per cell, 0..1
  float restLevel_ = -14.0f;     // current rest surface height, px (follows the lean)
  float downX_ = 0, downY_ = 1;  // smoothed gravity direction on screen
  float lastGx_ = 0, lastGy_ = 1;
  float slowSide_ = 0;          // slowly smoothed sideways push, g (for the sensitivity boost)
  float swell_ = 0, swellTarget_ = 0, swellTimer_ = 0;  // ambient swell, g
  float dropTimer_ = 1.0f;      // s until the next random disturbance
  bool desk_ = false;           // desk mode (setDeskMode)
  float dripTimer_ = 2.0f;      // desk mode: s until the next drip
  float sloshTimer_ = 15.0f;    // desk mode: s until the next push
  float quietTime_ = 0;         // s since the last splash or real motion
  float stillTime_ = 0;         // s the water has been visibly still
  float damping_ = 0.9f;        // current damping, 1/s (rises when the water churns)
  float particleBudget_ = 120;  // particles that may be emitted right now
  float hPrev_[N] = {};         // surface heights last update, for the rise rate
  float rate_[N] = {};          // how fast each cell's surface is rising, px/s

  struct Particle {
    float u, v;    // position in the water frame (px): u across, v up
    float vu, vv;  // velocity, px/s
    float life;    // seconds left
    uint8_t kind;  // 0 = dead, 1 = curl sheet, 2 = droplet, 3 = fleck riding the surface, 4 = drip
    uint8_t shape; // drips: 0 = 1x1, 1 = 1x2 (tall), 2 = 2x2; mass 1, 2, 4
    float vol;     // bowl model: water this piece carries (px^2), returned when it lands
  };
  static constexpr int MAX_PARTICLES = 480;
  Particle particles_[MAX_PARTICLES] = {};
  int nextParticle_ = 0;
  // Screen-space copy for rendering
  struct Dot { int16_t x, y; uint8_t r; uint16_t color; };
  static constexpr int MAX_DOTS = MAX_PARTICLES + 16;  // tall drips take two dots
  Dot dots_[MAX_DOTS];
  int dotCount_ = 0;

  // Per-frame render data, one entry per 1 screen px step across the bowl (u).
  // Wider than the bowl (half the diagonal, about 0.707 * WIDTH, + 2) so
  // rotated corner pixels stay in range: +-256 px on the 360 px screen.
  static constexpr int TABLE_OFFSET = NecklaceBoard::WIDTH * 181 / 256 + 2;
  static constexpr int TABLE_SIZE = 2 * TABLE_OFFSET;
  int32_t surfaceQ_[TABLE_SIZE] = {};  // surface height (v), 16.16 fixed point
  uint8_t foamPx_[TABLE_SIZE] = {};    // foam thickness, px (at most BAND_MAX)
  // The foam band's finished colours, per column and px of depth: one table
  // read per foam pixel keeps the pixel loop as lean as before the band fade.
  static constexpr int BAND_MAX = 16;
  uint16_t bandPx_[TABLE_SIZE][BAND_MAX] = {};
  uint8_t foamShade_[TABLE_SIZE] = {}; // froth colour: 0 = curl-sheet blue at the wall .. full froth
  int32_t hxQ_ = 0, hyQ_ = 0, dxQ_ = 0, dyQ_ = 0;  // water-frame axes
};
