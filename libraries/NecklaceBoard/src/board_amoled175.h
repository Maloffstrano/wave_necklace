// Board constants: Waveshare ESP32-S3-Touch-AMOLED-1.75 (round 466x466 AMOLED, CO5300).
// The ESP32 core has no entry for this board; select "Waveshare ESP32-S3-Touch-AMOLED-1.43"
// (same chip, flash and PSRAM) with PSRAM enabled (gives OPI), whose define picks this file.
//
// Pins from Waveshare's schematic and their board support package
// (github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75).
#pragma once
#include <stdint.h>

namespace NecklaceBoard {

constexpr const char *BOARD_NAME = "ESP32-S3-Touch-AMOLED-1.75";

// ---- Display ----
constexpr int16_t WIDTH = 466;
constexpr int16_t HEIGHT = 466;
constexpr int16_t COL_OFFSET = 6;  // the CO5300's memory is wider than the panel
constexpr int16_t ROW_OFFSET = 0;

// ---- Pins ----
constexpr int PIN_LCD_CS = 12;
constexpr int PIN_LCD_SCK = 38;
constexpr int PIN_LCD_D0 = 4;
constexpr int PIN_LCD_D1 = 5;
constexpr int PIN_LCD_D2 = 6;
constexpr int PIN_LCD_D3 = 7;
constexpr int PIN_LCD_TE = 13;
constexpr int PIN_LCD_RST = 39;
constexpr int PIN_I2C_SDA = 15;  // Wire: everything (touch, IMU, AXP2101, RTC, TCA9554, codec)
constexpr int PIN_I2C_SCL = 14;
constexpr int PIN_TP_INT = 11;
constexpr int PIN_TP_RST = 40;
constexpr int PIN_BTN_BOOT = 0;  // BOOT button, LOW when pressed (free after boot)

// The PWR button goes to the AXP2101's power key, and through a transistor to
// the TCA9554 expander's P4 (HIGH while pressed). It has no GPIO of its own,
// so it is polled over I2C: "pins" from EXPANDER_PIN_BASE up are expander bits.
constexpr int EXPANDER_PIN_BASE = 100;
constexpr int PIN_BTN_PWR = EXPANDER_PIN_BASE + 4;

// QSPI clock for the display. 466x466 RGB565 is 434 KB: about 11 ms per
// frame on the wire at 80 MHz (Waveshare's demos use 40 MHz: 22 ms).
constexpr int32_t DISPLAY_SPI_HZ = 80000000;

// ---- Brightness ----
// An AMOLED has no backlight: brightness is a panel command (0x51), 0..255.
constexpr uint16_t BACKLIGHT_MAX = 255;
constexpr uint16_t BACKLIGHT_MIN = 16;  // dimmest the hold-to-dim ramp goes: chosen for a dark theatre (2026-12-21)

}  // namespace NecklaceBoard
