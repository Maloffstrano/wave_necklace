// Shared pieces (NecklaceBoard.cpp) that each board's begin() calls.
// Not part of the public API.
#pragma once
#include "NecklaceBoard.h"

namespace NecklaceBoard {
namespace detail {

// Serial over native USB: never block on a full buffer (drop output instead).
void serialNoWait();

// True if a device answers at this address on Wire.
bool i2cPresent(uint8_t addr);

// Starts the QMI8658 on Wire (Wire.begin() must have been called).
void imuInit();

// Whole I2C transactions on Wire, including reading the bytes back out of
// Wire's buffer (Wire's own lock is released before that). Needed where the
// motion task and the loop share the bus. Recursive.
void i2cLock();
void i2cUnlock();

// Sends one command to the panel through the fast path (after fastInit()).
void panelCommand(uint8_t reg, const uint8_t *data = nullptr, size_t len = 0);

// Board hook: reads a button wired to an I/O expander (pin >= EXPANDER_PIN_BASE).
// True while pressed. Called from the motion task about every 20 ms.
bool readExpanderButton(int pin);

// Adds the fast DMA device to the display's SPI bus and allocates the strip
// buffers. Call after the Arduino_GFX display has started (shared bus).
bool fastInit();

}  // namespace detail
}  // namespace NecklaceBoard
