# Wave Necklace

Wearable display on a **Waveshare ESP32-S3-Touch-LCD-1.85** (round 360x360). The goal is an ocean wave simulation that responds to necklace movement (via the onboard QMI8658 IMU).
This folder is dedicated to the project: write code and project notes here.

## Layout
```
CLAUDE.md                     these notes
libraries/NecklaceBoard/      shared board support (display, touch, backlight); symlinked into ~/Documents/Arduino/libraries
hello_world_test/             first test sketch: rainbow text, edge dot, tap-to-dim
ocean_wave/                   the real project (currently a placeholder)
tools/                        build.sh (build + flash with date/commit), convert_waveshare_init.py (regenerates the panel init header)
backup/                       factory firmware dump (git-ignored)
3D/                           Waveshare STEP model + drawings for case design (git-ignored; links in things-I-learned.md)
```
- Each sketch folder has its own `sketch.yaml` (FQBN + port). **ocean_wave defaults to the 1.75 AMOLED** (the pendant). Build it for the 1.85 with
  `--fqbn esp32:esp32:waveshare_esp32_s3_touch_lcd_185:PartitionScheme=app3M_fat9M_16MB,CDCOnBoot=cdc`. hello_world_test is 1.85 only.
- **Three boards planned (2026-12-21):** the 1.75 pendant, a second board in a ball-shaped case, and the 1.85 (case to design).
- Board code goes in NecklaceBoard. Sketches keep only app logic (e.g. brightness levels, drawing).
- **Two boards (2026-11-24):** the board selected for the build picks the code, no switch to edit. NecklaceBoard.h checks `ARDUINO_WAVESHARE_ESP32_S3_TOUCH_LCD_185` -> board_lcd185.h/.cpp, or `ARDUINO_WAVESHARE_ESP32_S3_TOUCH_AMOLED_143` (the core has no 1.75 entry; this stands in) -> board_amoled175.h/.cpp (working since 2026-12-21; build with `PSRAM=enabled`, which gives OPI). Board files hold constants (size, pins, offsets, brightness range) and begin/touch/backlight/power; NecklaceBoard.cpp has the shared IMU, motion task, fast strip path and buttons (helpers in board_internal.h). The 1.85 build warns on serial if an AXP2101 (0x34, AMOLED only) answers.
- **Design pixels (ocean_wave/Scale.h):** all tuning is in pixels of the 360 px screen. Physics runs in design px on every board; only rendering (SideView tables, particle dots, pool cell size) and touch/gesture distances are scaled by `SCALE = WIDTH / 360` (exactly 1 on the 1.85). Keep new tuning values in design px.
- The `~/Documents/Arduino/libraries/NecklaceBoard` symlink must exist on any machine that builds this (recreate after cloning).

## Toolchain
- No `arduino-cli` on PATH. Use the copy bundled with Arduino IDE, always with the IDE's config:
  ```sh
  CLI="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
  "$CLI" --config-file ~/.arduinoIDE/arduino-cli.yaml compile -u ocean_wave   # build + upload a sketch folder
  ```
- **Normal way to flash: `tools/build.sh`** (default ocean_wave; extra args go to compile, e.g. `--fqbn ...`; `NO_UPLOAD=1` to only compile). It writes a git-ignored `build_info.h` (date + 5-char SHA, `+` = uncommitted changes) for that one build, so the diagnostics screen shows e.g. `2026-12-21 f9a92`. IDE builds show `<compile date> IDE`.
- ESP32 core esp32:esp32 3.3.12. GFX Library for Arduino 1.6.9 (in ~/Documents/Arduino/libraries).
- esptool: `~/Library/Arduino15/packages/esp32/tools/esptool_py/<ver>/esptool`. The version changes on core upgrades, so glob for it.

## Git / GitHub
- Public repo: https://github.com/Maloffstrano/wave_necklace (the user's **personal** account Maloffstrano, never a work account).
- `gh` is at `~/bin/gh` (not on PATH), signed in as Maloffstrano.
- Repo-local git config: identity `Maloffstrano <Maloffstrano@users.noreply.github.com>`, and a credential helper using `~/bin/gh auth git-credential`. There is no global git config; keep it that way.
- MIT licence. README credits Waveshare and Adafruit; keep them when editing.

## Board quirks
- **Partition scheme:** the board's default `esp_sr_16` fails to upload (expects a speech model `srmodels.bin`). Use `PartitionScheme=app3M_fat9M_16MB`.
- `CDCOnBoot=cdc` so Serial goes over native USB. The port name depends on which Mac USB socket is used (seen: `/dev/cu.usbmodem101`, `/dev/cu.usbmodem1101`). Update `default_port` in each sketch.yaml if uploads say the port doesn't exist.
- Reading serial without the IDE: `stty -f <port> 115200 raw; cat <port>` (kill it after a few seconds). `arduino-cli monitor` exits immediately when stdin isn't a terminal.
- A large `read-flash` at `-b 921600` failed with serial corruption, but the default baud works.
- Chip: ESP32-S3R8 (8MB PSRAM, OPI), 16MB flash.

## AMOLED 1.75 quirks (2026-12-21; constants in board_amoled175.h)
- Pins from Waveshare's GitHub (waveshareteam/ESP32-S3-Touch-AMOLED-1.75) and schematic: LCD QSPI CS 12, SCK 38, D0..D3 4-7, RST 39, TE 13; one I2C bus `Wire` SDA 15 / SCL 14 (400 kHz) for CST9217 touch (0x5A, INT 11, RST 40), QMI8658 (0x6B), AXP2101 (0x34), PCF85063, TCA9554 (0x20); BOOT = GPIO0.
- **Shared I2C bus:** every transaction (including reading bytes out of Wire's buffer) holds `detail::i2cLock()`; Wire's own lock is released before the bytes are read.
- **Rotation:** CO5300 via Arduino_CO5300 (column offset 6). The panel's native up is 90 degrees off; MADCTL 0x60 (MV|MX) makes it upright with USB-C down, no cost per frame, offsets unchanged. Touch then maps x = 465 - raw_y, y = raw_x. IMU: screen gravity = (ax, ay).
- **PWR button:** no GPIO; AXP2101 power key, mirrored on TCA9554 P4 (HIGH while pressed). Polled by the motion task every 20 ms (Button with pin >= EXPANDER_PIN_BASE). powerOff() sets AXP2101 reg 0x10 bit 0.
- **Power status:** `NecklaceBoard::readPower()` (AXP2101: STATUS1 0x00 bit5 USB / bit3 battery, STATUS2 0x01 bits6:5 = 01 charging, bits2:0 = 100 full, battery mV 0x34-0x35 (13 bits), fuel gauge % 0xA4; begin() turns on battery detection 0x68, voltage ADC 0x30, gauge 0x18). The 1.85 returns known = false. The sketch reads it once a second: a line on the diagnostics screen and in the serial log. For battery-life tests stay on the wave screen (the diagnostics screen is mostly black, which an AMOLED doesn't power).
- **Brightness:** panel command 0x51, 0..255 (sent through the fast path). Dark-theatre minimum chosen by the user: 16 (BACKLIGHT_MIN). Level 3 looks black.
- 35 FPS on the wave screen (draw ~12 ms, flush ~17 ms, render CPU 15 ms) at DISPLAY_SPI_HZ 80 MHz.
- The diagnostics screen shows the build date and commit (see tools/build.sh under Toolchain).

## Pinout of the LCD 1.85 (from Waveshare wiki; also constants in board_lcd185.h)
| Function | Pin |
|---|---|
| LCD QSPI CS / SCK | 21 / 40 |
| LCD D0..D3 | 46, 45, 42, 41 |
| LCD TE | 18 |
| LCD backlight | 5 |
| I2C `Wire` SDA / SCL (expander, IMU QMI8658, RTC PCF85063) | 11 / 10 |
| Touch CST816 `Wire1` SDA / SCL / INT | 1 / 3 / 4 |
| TCA9554 expander (0x20) | EXIO1 = touch reset (bit0), EXIO2 = LCD reset (bit1), EXIO3 = SD CS, EXIO4/5 = IMU INT2/INT1 |

- LCD and touch resets are on the expander. NecklaceBoard::begin() pulses them before display init.
- **The GFX library's built-in ST77916 init tables do NOT work** (vertical coloured stripes, plus temporary image retention). Use `st77916_waveshare_init.h`, generated from Waveshare's demo with COLMOD 16-bit sent first.
- Waveshare ships two panel revisions. Register 0x04 is read over QSPI via esp_lcd before Arduino_GFX takes the bus: `00 02 7F 7F` means rev2, otherwise rev1.
- Reference drivers are in Waveshare's demo zip (Google Drive link on the wiki, about 200 MB), under `Arduino/examples/LVGL_Arduino/`. It also has QMI8658 IMU code (Gyro_QMI8658.cpp), which will be useful for ocean_wave.
- **Fast frame output (NecklaceBoard::drawFrame / drawRows):** a second SPI device on the display bus, rendering strips of 20 rows into two DMA buffers in internal RAM, overlapped with sending. Pixels must be in panel byte order (`panelColor()`). Requires the GFX bus to be created with `is_shared_interface = true`, otherwise the library holds the bus forever and our device hangs. After using the fast path, don't draw on the panel through the Arduino_GFX object (its cached address window goes stale); use `clearScreen()` etc. instead.
- Performance (2026-11-11): wave test pattern 82 FPS (12.2 ms: 3.2 prepare + 9.0 render/send overlapped, of which 7.9 ms CPU). Diagnostics screen 41 FPS (its PSRAM canvas clear/draw costs about 12.7 ms). The second core is still unused.
- **IMU reads run in a FreeRTOS task on core 0** (NecklaceBoard::startMotionTask, 250 Hz). Use latestMotion(m, peakJolt); don't call readMotion() from the loop once it's running. "Jolt" = distance of acceleration from its ~0.1 s average, all axes, peak since last call.
- **The QMI8658 accelerometer low-pass filter must stay OFF** (CTRL5 = 0x10). Its narrowest mode (~7 Hz at 250 Hz) flattened a fist bang from >2 g to 0.01 g. Smoothing for tilt is done in software.
- Measured jolts on the desk: rest ~0, typing nearby 0.07 g, three-finger tap 0.2 g, fist bang >2 g. Splash threshold 0.1 g. Walking while worn is still untested (footsteps may be 0.1-0.5 g).
- **Material (ocean_wave/Material.h/.cpp):** everything about the fluid (wave physics, splashes, curl, foam, colours, pool ripples) is one struct of floats; WATER holds the tuned values. SideView/PoolView::setMaterial() applies one (and rebuilds colour tables, cheap enough per frame). Material::mix() blends two field by field. Bowl constants (lean levels, grid, steps, safety limits) stay in the views.
- **Water model: the bowl** treats the circle as the container: non-linear shallow-water equations over the round floor (bed = -sqrt(R^2-u^2)) with wet/dry cells, Rusanov flux + hydrostatic reconstruction (well-balanced, depth >= 0), substeps sized by CFL 0.45, damping x0.5 (the scheme adds its own smoothing). Bowl curl: water climbing past the equator (where the wall overhangs) is skimmed off and launched as curl pieces carrying 4 px^2 of water each, at the edge's climbing speed x curlSpeedGain x1.5; landing pieces return their water. (The original flat "classic" tank with the circle as a mask was removed 2026-12-21; the user prefers the bowl physics. Material::depth and ::smoothing went with it: only classic used them.) Foam floats with the flow; a forming curl clears foam and flecks within 40 px of its wall.
- Side view (ocean_wave/SideView.cpp): 1D shallow-water sloshing in a frame aligned with smoothed gravity (0.35 s), numerical diffusion against the zig-zag instability, square-root boost for small motions, ambient swell, ambient drops only once the water is visibly still (all flow < 6 px/s for 2 s and 3 s since the last disturbance), splashes from jolts, anti-aliased waterline, checkerboard dither against RGB565 banding. Wave speed 165 px/s ("slow and stately", halved from 330; splash gain lowered to match). Wall curl is a thick tongue that starts in Material::curlBase (water: froth, since 2026-11-24; lava/mercury: the body colour) and thins and pales as it climbs (launch gain 2.8, no launch below 220 px/s, emit rate 0.04); falling pieces turn white and land as flecks that ride the surface for 0.8 s; the foam line fades to curlBase within 50 px of the wall. About 51-53 FPS with the bowl model and crest foam, FPS overlay on (2026-11-24: render 14.6-15.2 ms depending on the tilt). The file is compiled with -O3.
- **Crest foam (2026-11-24):** the foam line is 1 px in valleys and up to 1 + Material::crestFoamPx at crests (water 7 -> 8 px, lava 3, mercury 0), measured against the local average surface (±12 cells, small ripples compared with at least 8 px, so tilt and ripples stay thin). The band's top shades from froth to Material::crestFroth (near-white for water) with crest height or foam, whichever is larger (full white at half a crest); its lower half fades into the water. Ambient drops in water stay invisible but leave a foam flash at the impact (1.0 centre, 0.6 either side) that drifts off with the ripples. Finished band colours are precomputed per column (bandPx_, 16 KB) so a foam pixel is one table read.
- **Pixel loop performance lessons (2026-11-24):** `fmaxf`, `fminf` and float division are library calls on this chip (seen with nm: fmaxf, __divsf3), so keep them out of per-pixel or per-entry loops. In the side view pixel loop, an extra lookup on the rare foam path slowed every pixel by 1.5 ms: the compiler hoisted it above the branch and ran out of registers. Fixed with `__builtin_expect` on the foam test, plain `int` counters, member arrays copied to local pointers, and the two dither tables interleaved ([depth][phase], phase flips one bit). Check the disassembly (xtensa-esp32s3-elf-objdump in the esp-x32 tools folder) before guessing.
- **Measuring:** the board is only propped up and moves whenever it's picked up, and its tilt changes how much of the screen is water (dearer to draw than sky), so render time shifts by ~0.7 ms between placements. Compare versions only back to back without touching the board (flash A, average ~15 s of the serial log, flash B, average). The FPS overlay on the wave screen is `showFpsLabel` in ocean_wave.ino (kept false in commits).
- Keep trig arguments small: wrap time-based phases with `fmodf(..., 2*PI)`. `sinf()` slows down a lot for large arguments, which made the frame rate decay from 82 to 50 FPS over a few minutes.
- The side view costs more to draw upside down (render ~27 ms vs 15 upright, 31 FPS on the 1.75): every strip has more liquid in it.
- A bare board lying on its back tips about 5 degrees (0.083 g, it rests on the parts on its back), so the pool's light area turns toward its high side; that's the tip, not a sensor error. MIN_TIP (0.01 g) could go to ~0.03 if a cased board on a desk still drifts.
- Pool (ocean_wave/PoolView.cpp, lean > 80, back below 72): 2D wave equation on a 91x91 grid of 4 px cells at 120 steps/s, shaded by slope, resting colour = the full side view's depth gradient oriented by the flat necklace's slight tip. Calm on entry; bumps ignored for 1.5 s (setting down) and around taps (a tap shakes a hand-held board: jolts are held back one frame). One ripple per tap, a ring from the rim for jolts > 0.6 g; smaller bumps (handling it) and random drops do nothing. The light area swings round at most 1.5 rad/s, so it never jumps across when the tip reverses. About 46 FPS (2026-11-24, with the FPS overlay: render 10.2 ms, update ~10.7 ms). The renderer steps the shade by one addition per pixel within each cell (cell boundaries in a per-column table); a general per-pixel version cost 2 ms more. The update is now the biggest cost: the 91x91 wave physics at 120 steps/s, about 3 ms per step.
- Brightness: touch and hold 0.6 s -> dimmest, held there 0.8 s, then ramps (exponentially) to full over 2.5 s; release keeps it. Quick taps are free (pool ripples).
- Touch: CST816 at 0x15. NecklaceBoard::readTouch(x, y) gives the position. Register 0x02 = finger count. Write non-zero to 0xFE to disable auto-sleep.
- Backlight: LEDC on GPIO5, 20 kHz, 10-bit; duty 1024 = fully on.
- Buttons: BOOT = GPIO0 (active low, free after boot); PWR = GPIO6 (active low); RST is a hardware reset. **Power latch GPIO7 must be HIGH or the board turns off on battery when PWR is released.** NecklaceBoard::begin() sets it; powerOff() clears it.
- ocean_wave controls: BOOT short press toggles Wave/Diagnostics screens; short PWR press calms the water (SideView::reset); hold PWR 2 s = power off.
- Materials: WATER, MERCURY (heavy liquid metal: settles fast, round beads that bounce off the wall, a thin highlight instead of foam, gunmetal to silver), LAVA (thick, slow, glowing; gas bubbles in still lava: a small blob pops off the surface, tiny rings in the pool; made redder 2026-12-21 to stand apart from honey), HONEY (2026-12-21: the thickest, waves 35 px/s, damping 5.5, low sensitivity so it slumps instead of sloshing, sticky stretchy curl, glossy highlight, yellow-gold). Swipe right (> 80 px within 0.6 s, mostly horizontal) steps water -> mercury -> lava -> honey, left steps back (wraps; new materials go at the end of MATERIALS because NVS stores the index); every Material field blends over 1.5 s (smoothstep), from whatever is showing. A finger that moves > 25 px can't start hold-to-dim. Brightness and the material are saved in NVS (Preferences namespace "necklace": keys "brightness", "material"; older "lava" flag is read once as a fallback), written only when settled (finger lifted after dimming, or on a swipe) to spare the flash.
- **Name label (ocean_wave/NameLabel.h/.cpp, 2026-12-21):** after a swipe the liquid's name (MATERIAL_NAMES) shows near the USB edge in white FreeSerif Italic (24 pt on the 1.75, 18 pt on the 1.85) with a soft blurred dark shadow: 0.15 s pop-in, 1 s hold, 0.5 s fade. Drawn once per swipe into 8-bit masks (internal RAM), composited in the strip renderer over the liquid. **Turns with the board (2026-12-21):** drawn upright, then turned (bilinear) so it's level with the liquid's smoothed down, placed towards that down; the turned masks hold up to (W+H)^2/2 px each with per-row spans; 23 ms upright, 31 ms turned (one frame). The power-on dedication turns too (copyTurnedStrip samples the hud canvas turned; upright within ~1 degree, or lying flat, uses the plain copy). Swipes are measured along level (at right angles to the liquid's down), so a board stood sideways still swipes left/right. The user: fast enough fade is right ("nice to get the text out of the way").
- **Power-on dedication (2026-12-21):** a personal line typed out on black (0.25 s per character, 0.125 s per space; 5 s hold; 0.8 s fade by brightness; then the liquid fades in over 1.2 s via wakeFadeMs). Only on a power-on reset (`esp_reset_reason() == ESP_RST_POWERON`), not after a flash; a tap skips. The texts are personal: they live in the git-ignored `ocean_wave/dedication.txt` ("key: text" lines, ASCII only) and are **never committed or quoted in public files**. `FOR=key tools/build.sh` puts one into that build, the board saves it in NVS ("dedication"); later builds keep it; `FOR=none` clears it.
- **Charging (desk) mode (2026-12-21):** while `readPower().usb` (charging or full; AMOLED boards only), SideView/PoolView::setDeskMode(true): visible drips fall from the top of the bowl every 7-10 s, each with a mass (1x1 = 1, 1x2 tall = 2, 2x2 = 4; chance ~ 1/mass; 2x1 was dropped, indistinguishable from 1x2); the ripple/foam (pool: dimple depth and width) scale with mass. Every 20-45 s a push of 0.3-0.8 x maxSplash on the slowest slosh mode. No rest on USB (face-down still blanks). Plugging in/out with a battery shows "Charging N%" / "Full" / "Battery N%" via NameLabel. `DESK_DRIP_TEST` (SideView.cpp, PoolView.cpp) = a drip every 2 s cycling the sizes, for testing; keep false in commits.
- Fonts: the built-in font looks blocky when scaled. Use GFXfont files (Adafruit FreeFonts with the `#include <Adafruit_GFX.h>` line removed). They draw no background, so recolouring identical text is flicker-free, but changing the text needs an erase.

## Status and next steps (as of 2026-11-10)
- hello_world_test works: rainbow text, dot every 1 s, tap cycles 4 backlight levels.
- User feedback: the dimmest level (duty 10/1024) is right for a dark room. Keep it.
- Likely change: 3 brightness levels (3 taps per cycle). Slide-to-dim was judged overkill.
- **This board's accelerometer was stuck (2026-11-11):** ay was pinned at full scale on every range (+4/+8/+16 g) and ax/az were wrong. Waveshare's factory firmware showed the same, so it's hardware. It later came unstuck (|a| reads about 0.98 g at rest) after tapping, a factory-firmware run (8 kHz ODR) and soft resets, which fits MEMS stiction. It may stick again after a knock. The code should sanity-check |a| (about 1 g at rest) and fall back to the gyro if the accelerometer is implausible. The gyro has always worked.
- **Orientation design (decided 2026-11-11, details in things-I-learned.md):** "lean" = tilt from vertical (0 upright, +90 flat face up, -90 face down; face down reads az = +1 g). Worn lean measured +26 to +34 upright, +50 leaning back in a chair, +66 big lean. Side view (1D sloshing); from lean 40 to 80 the water level rises until only a sliver of sky is left (replaces the planned crossfade, 2026-11-11); top-down ripple pool above 80; return to side view below 72. Lean averaged over about 0.5 s; sloshing uses raw readings. Face down: blank and wake when picked up (done: smoothed lean < -70 blanks, > -50 wakes). Still and flat for about 30 s: rest (done: in the pool, 30 s without touch or a bump > 0.08 g fades the backlight out over 3 s and stops drawing; touch, bump or lifting wakes it with a 0.3 s fade-in to the chosen brightness). All backlight changes go through updateBacklight() in ocean_wave.ino. Ripples when flat come from table bumps, touch (ripple at the finger) and random drops.
- The user is collecting photos and videos for a future design-process document; things-I-learned.md doubles as its source (may be renamed). Keep adding design decisions and measurements there.
- Next: build ocean_wave (wave simulation driven by the IMU). Show frame time and FPS from the first version. The user may switch to Claude Fable 5.2 if more performance is needed, so decide on measured numbers.

## Backup
- `backup/factory_firmware_16MB.bin`: full flash dump of the factory firmware (2026-11-10), not in git. To restore it:
  `esptool --port /dev/cu.usbmodem101 write-flash 0 backup/factory_firmware_16MB.bin`
