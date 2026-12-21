// Board code: Waveshare ESP32-S3-Touch-AMOLED-1.75 (CO5300 AMOLED, CST9217
// touch, AXP2101 power chip, TCA9554 expander). Everything on I2C shares one
// bus (Wire), so every transaction here holds detail::i2cLock().
#include "NecklaceBoard.h"
#if NECKLACE_BOARD_AMOLED175

#include "board_internal.h"
#include <Wire.h>

namespace NecklaceBoard {

// ---- CST9217 touch ----
static constexpr uint8_t CST9217_ADDR = 0x5A;
static constexpr uint8_t CST9217_READ_HI = 0xD0;  // read command 0xD000
static constexpr uint8_t CST9217_READ_LO = 0x00;
static constexpr uint8_t CST9217_ACK = 0xAB;

// ---- AXP2101 power chip ----
static constexpr uint8_t AXP2101_ADDR = 0x34;
static constexpr uint8_t AXP2101_STATUS1 = 0x00;        // bit 5: USB (VBUS) good, bit 3: battery present
static constexpr uint8_t AXP2101_STATUS2 = 0x01;        // bits 6:5: 01 charging; bits 2:0: 100 charge done
static constexpr uint8_t AXP2101_COMMON_CONFIG = 0x10;  // bit 0: power off
static constexpr uint8_t AXP2101_GAUGE_CTRL = 0x18;     // bit 3: fuel gauge on
static constexpr uint8_t AXP2101_ADC_CTRL = 0x30;       // bit 0: measure battery voltage
static constexpr uint8_t AXP2101_VBAT_H = 0x34;         // battery mV: 13 bits, 0x34 (low 5 bits) and 0x35
static constexpr uint8_t AXP2101_VBAT_L = 0x35;
static constexpr uint8_t AXP2101_BAT_DETECT = 0x68;     // bit 0: battery detection on
static constexpr uint8_t AXP2101_BAT_PERCENT = 0xA4;    // fuel gauge, 0..100

// ---- TCA9554 IO expander ----
static constexpr uint8_t TCA9554_ADDR = 0x20;
static constexpr uint8_t TCA9554_INPUT = 0x00;

static constexpr uint8_t PANEL_MADCTL = 0x20 | 0x40;  // MV (row/column exchange) | MX

static Arduino_DataBus *bus = nullptr;
static Arduino_GFX *gfx = nullptr;
static bool fastReady = false;

static bool regWrite(uint8_t addr, uint8_t reg, uint8_t value) {
  detail::i2cLock();
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(value);
  bool ok = Wire.endTransmission() == 0;
  detail::i2cUnlock();
  return ok;
}

static bool regRead(uint8_t addr, uint8_t reg, uint8_t &value) {
  detail::i2cLock();
  bool ok = false;
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) == 0 && Wire.requestFrom(addr, (uint8_t)1) == 1) {
    value = Wire.read();
    ok = true;
  }
  detail::i2cUnlock();
  return ok;
}

static void setBits(uint8_t addr, uint8_t reg, uint8_t bits) {
  uint8_t v;
  if (regRead(addr, reg, v) && (v & bits) != bits) regWrite(addr, reg, v | bits);
}

static void powerInit() {
  setBits(AXP2101_ADDR, AXP2101_BAT_DETECT, 0x01);
  setBits(AXP2101_ADDR, AXP2101_ADC_CTRL, 0x01);
  setBits(AXP2101_ADDR, AXP2101_GAUGE_CTRL, 0x08);
}

PowerStatus readPower() {
  PowerStatus p;
  uint8_t s1, s2;
  if (!regRead(AXP2101_ADDR, AXP2101_STATUS1, s1) || !regRead(AXP2101_ADDR, AXP2101_STATUS2, s2)) return p;
  p.known = true;
  p.usb = s1 & 0x20;
  p.battery = s1 & 0x08;
  p.charging = ((s2 >> 5) & 0x03) == 0x01;
  p.charged = (s2 & 0x07) == 0x04;
  if (p.battery) {
    uint8_t h, l, pct;
    if (regRead(AXP2101_ADDR, AXP2101_VBAT_H, h) && regRead(AXP2101_ADDR, AXP2101_VBAT_L, l)) {
      p.millivolts = ((h & 0x1F) << 8) | l;
    }
    if (regRead(AXP2101_ADDR, AXP2101_BAT_PERCENT, pct) && pct <= 100) p.percent = pct;
  }
  return p;
}

static void touchInit() {
  pinMode(PIN_TP_INT, INPUT_PULLUP);
  pinMode(PIN_TP_RST, OUTPUT);
  digitalWrite(PIN_TP_RST, LOW);
  delay(10);
  digitalWrite(PIN_TP_RST, HIGH);
  delay(50);
  if (!detail::i2cPresent(CST9217_ADDR)) Serial.println("NecklaceBoard: CST9217 touch not found");
}

Arduino_GFX *begin() {
  detail::serialNoWait();
  pinMode(PIN_BTN_BOOT, INPUT_PULLUP);

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);  // one bus for everything: keep it fast
  Serial.printf("NecklaceBoard: built for the %s\n", BOARD_NAME);
  if (!detail::i2cPresent(AXP2101_ADDR)) {
    Serial.println("NecklaceBoard: WARNING: no AXP2101 power chip answered. This firmware was built"
                   " for the AMOLED 1.75; is this the LCD 1.85? Pick the right board and rebuild.");
  }

  // Shared: Arduino_GFX only holds the SPI bus while it draws, so our fast
  // DMA device (fastInit) can use the same bus.
  bus = new Arduino_ESP32QSPI(PIN_LCD_CS, PIN_LCD_SCK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3,
                              true /* is_shared_interface */);
  gfx = new Arduino_CO5300(bus, PIN_LCD_RST, 0 /* rotation */, WIDTH, HEIGHT,
                           COL_OFFSET, ROW_OFFSET, 0, 0);
  if (!gfx->begin(DISPLAY_SPI_HZ)) {
    Serial.println("NecklaceBoard: gfx->begin() failed");
    return nullptr;
  }
  gfx->fillScreen(RGB565_BLACK);
  // The panel's own "up" is 90 degrees from the necklace's (USB-C down).
  // Arduino_CO5300 only offers flips, but MADCTL's row/column exchange works:
  // MV + MX turns the picture 90 degrees clockwise, upright with USB-C down.
  bus->beginWrite();
  bus->writeC8D8(0x36, PANEL_MADCTL);
  bus->endWrite();

  powerInit();
  touchInit();
  detail::imuInit();
  fastReady = detail::fastInit();
  setBacklight(BACKLIGHT_MAX);
  return gfx;
}

int panelRevision() { return 1; }

void setBacklight(uint16_t level) {
  uint8_t b = level > BACKLIGHT_MAX ? BACKLIGHT_MAX : (uint8_t)level;
  if (fastReady) {
    detail::panelCommand(0x51, &b, 1);  // write display brightness
  } else if (gfx) {
    static_cast<Arduino_CO5300 *>(gfx)->setBrightness(b);
  }
}

bool readTouch(int16_t &x, int16_t &y) {
  // Write the read command, read the report, then acknowledge it.
  // Report: finger 0 in bytes 0..4 (state in the low nibble of byte 0,
  // 6 = touching; X and Y as 12 bits: bytes 1, 2 high, byte 3 low nibbles),
  // byte 5 = finger count, byte 6 = 0xAB when the report is valid.
  uint8_t b[15];
  bool ok = false;
  detail::i2cLock();
  Wire.beginTransmission(CST9217_ADDR);
  Wire.write(CST9217_READ_HI);
  Wire.write(CST9217_READ_LO);
  if (Wire.endTransmission(false) == 0 && Wire.requestFrom(CST9217_ADDR, (uint8_t)sizeof(b)) == sizeof(b)) {
    for (auto &v : b) v = Wire.read();
    ok = true;
  }
  Wire.beginTransmission(CST9217_ADDR);
  Wire.write(CST9217_READ_HI);
  Wire.write(CST9217_READ_LO);
  Wire.write(CST9217_ACK);
  Wire.endTransmission();
  detail::i2cUnlock();

  if (!ok || b[6] != CST9217_ACK) return false;
  uint8_t fingers = b[5] & 0x7F;
  if (fingers == 0 || fingers > 2) return false;
  if ((b[0] & 0x0F) != 0x06) return false;  // lifted
  // The touch panel's axes are turned 90 degrees from the picture
  // (the picture is rotated with MADCTL, see begin()).
  int16_t rx = (int16_t)((b[1] << 4) | (b[3] >> 4));
  int16_t ry = (int16_t)((b[2] << 4) | (b[3] & 0x0F));
  x = (int16_t)(HEIGHT - 1 - ry);
  y = rx;
  return true;
}

bool isTouched() {
  int16_t x, y;
  return readTouch(x, y);
}

bool detail::readExpanderButton(int pin) {
  uint8_t in;
  if (!regRead(TCA9554_ADDR, TCA9554_INPUT, in)) return false;
  return (in >> (pin - EXPANDER_PIN_BASE)) & 1;  // PWR: HIGH while pressed
}

void powerOff() {
  setBacklight(0);
  uint8_t v = 0;
  regRead(AXP2101_ADDR, AXP2101_COMMON_CONFIG, v);
  regWrite(AXP2101_ADDR, AXP2101_COMMON_CONFIG, v | 0x01);
}

}  // namespace NecklaceBoard

#endif  // NECKLACE_BOARD_AMOLED175
