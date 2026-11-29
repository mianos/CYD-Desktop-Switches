#pragma once
#include "driver/gpio.h"

// Sunton ESP32-3248S035C: classic ESP32-WROOM-32 module, 4 MB flash, no PSRAM,
// 3.5" 320x480 ST7796 panel with **capacitive** GT911 touch, an LDR on ADC1 and
// an RGB status LED. Bedroom panel.
//
// Why this board for the bedroom: the WROOM's PCB antenna is properly matched
// over a real ground plane and beats the ceramic chip on the Waveshare handsomely
// at the range the bedroom bed-to-desk distance is. The cost is the camera, the
// PSRAM and 12 MB of flash — so the light meter becomes the on-board LDR and the
// partition table shrinks to two 1.875 MiB OTA slots (partitions-4mb.csv).
//
// The "C" suffix is not reliable in listings: the CYD project found boards sold
// as 3248S035C that were resistive (XPT2046) with an ILI9486 instead. Resistive
// is not just a worse touch — the stock wiring puts XPT2046 on the LCD's SPI bus,
// which then has to run at the controller's 2.5 MHz and makes a 320x480 repaint
// take around a second. A capacitive board keeps the LCD on its own 80 MHz bus.
// Check on arrival: a GT911 answers on I2C at 0x5D and 0x14, an XPT2046 does not.
//
// Pins are from the Sunton board support package (ardnew/ESP32-3248S035), whose
// own notes flag the resistive/capacitive difference. They are the wiring, not a
// choice — do not move them to taste.
#define BOARD_PANEL_ST7789 0
#define BOARD_PANEL_ST7796 1
#define BOARD_PANEL_ILI9341 0
#define BOARD_TOUCH_I2C_CST816S 0
#define BOARD_TOUCH_I2C_GT911 1
#define BOARD_TOUCH_XPT2046 0
#define BOARD_LED_ACTIVE_LOW 1
#define BOARD_HAS_CAMERA 0
#define BOARD_HAS_LDR 1
#define BOARD_HAS_RGB_LED 1

namespace board {

// --- Display: ST7796 over SPI2 -------------------------------------------------
// The panel has a MISO pin but nothing drives it usefully, so reads are off.
// The vendor BSP runs 80 MHz; 40 is the same deliberate bring-up median the
// Waveshare board uses and can go up once the panel is proven.
constexpr gpio_num_t kLcdSclk      = GPIO_NUM_14;
constexpr gpio_num_t kLcdMosi      = GPIO_NUM_13;
constexpr gpio_num_t kLcdMiso      = GPIO_NUM_12;
constexpr gpio_num_t kLcdCs        = GPIO_NUM_15;
constexpr gpio_num_t kLcdDc        = GPIO_NUM_2;
constexpr gpio_num_t kLcdRst       = GPIO_NUM_NC;  // tied to the board reset
constexpr gpio_num_t kLcdBacklight = GPIO_NUM_27;  // LEDC dimmed, active high

// --- Touch: GT911 on I2C1 ------------------------------------------------------
// Its own bus. INT and RST are wired on this board and the GT911 needs the reset
// pulse to come up at a known address, so both are given to the driver.
constexpr gpio_num_t kI2cSda = GPIO_NUM_33;
constexpr gpio_num_t kI2cScl = GPIO_NUM_32;
constexpr gpio_num_t kTouchIrq = GPIO_NUM_21;
constexpr gpio_num_t kTouchRst = GPIO_NUM_25;
constexpr int kTouchI2cPort = 1;

// BOOT strap button: the one control that is not on the glass. Used to
// enter touch calibration at runtime.
constexpr gpio_num_t kBootButton = GPIO_NUM_0;

constexpr int kLcdSpiHz = 40 * 1000 * 1000;
constexpr int kI2cHz    = 400 * 1000;

// --- Light-dependent resistor ---------------------------------------------------
// On ADC1 channel 6 (GPIO 34, input only), the top of a divider fed from 3V3, so
// the voltage rises with light. If a unit turns out to be wired the other way
// round the symptom is a reading that falls when a lamp comes on; set this to 1
// rather than editing the sample path.
constexpr int  kLdrAdcChannel = 6;
constexpr bool kLdrInverted   = false;

// --- RGB status LED -------------------------------------------------------------
// Three LEDC channels, active low. The bedroom panel dims to a floor of a few
// percent at night, so a bright status LED on the same box is worth not having
// on full: setLed() scales with the backlight.
constexpr gpio_num_t kLedR = GPIO_NUM_4;
constexpr gpio_num_t kLedG = GPIO_NUM_16;
constexpr gpio_num_t kLedB = GPIO_NUM_17;

// --- Geometry and orientation --------------------------------------------------
// Portrait glass, landscape framebuffer, as on the office panel: swap the axes,
// then mirror X. The ST7796 is driven in BGR here (the panel is wired that way);
// with RGB order the picture comes out with red and blue exchanged.
constexpr bool kSwapXY  = true;
constexpr bool kMirrorX = true;
constexpr bool kMirrorY = false;
constexpr bool kRgbOrderBgr = true;

constexpr bool kTouchSwapXY  = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;

// Placeholders until this unit is calibrated on a grid: the GT911 reports in the
// glass's portrait axes, so the long axis is 0-479 and the short one 0-319. They
// are only sane starting values — a press lands roughly where it should, not
// exactly, until the real numbers are recorded here.
constexpr bool kTouchTransposed = true;
constexpr int kTouchRawXMin = 0;
constexpr int kTouchRawXMax = 479;
constexpr int kTouchRawYMin = 319;
constexpr int kTouchRawYMax = 0;

constexpr int kNativeW = 320;  // the glass, as the panel addresses it
constexpr int kNativeH = 480;
constexpr int kWidth   = kNativeH;  // the framebuffer, as this code draws it
constexpr int kHeight  = kNativeW;

}  // namespace board
