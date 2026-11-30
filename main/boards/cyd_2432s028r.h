#pragma once
#include "driver/gpio.h"

// Cheap Yellow Display (ESP32-2432S028R): ESP32-WROOM-32, 4 MB flash, no PSRAM,
// 2.8" 320x240 ILI9341 with a resistive XPT2046 touch, an LDR on ADC1 and a
// three-pin RGB LED. Pins are fixed by the PCB, so there is nothing to configure.
//
// This is the board the project started on and, until a 3.5" arrives, the
// bedroom panel: the WROOM's PCB antenna is properly matched where the
// Waveshare's ceramic chip is not, which is the whole point of the move. It
// costs the camera (the LDR replaces it as the light meter), the PSRAM and the
// screen size, and it is resistive rather than capacitive — a press needs a
// little more intent and the glass shows it.
//
// Unlike the 3.5" CYD, the XPT2046 here is **not** on the display's SPI bus: it
// has its own pins (25/32/39) and its own bus, so the LCD keeps its 40 MHz.
//
// Pins, orientation and the touch ranges below all come from the office project
// this one was ported from, where they were calibrated on this exact glass.
#define BOARD_PANEL_ST7789 0
#define BOARD_PANEL_ST7796 0
#define BOARD_PANEL_ILI9341 1
#define BOARD_TOUCH_I2C_CST816S 0
#define BOARD_TOUCH_I2C_GT911 0
#define BOARD_TOUCH_XPT2046 1
#define BOARD_HAS_CAMERA 0
#define BOARD_HAS_LDR 1
#define BOARD_HAS_RGB_LED 1
#define BOARD_LED_ACTIVE_LOW 0

namespace board {

// --- Display: ILI9341 over SPI2 -------------------------------------------------
constexpr gpio_num_t kLcdMosi      = GPIO_NUM_13;
constexpr gpio_num_t kLcdMiso      = GPIO_NUM_12;
constexpr gpio_num_t kLcdSclk      = GPIO_NUM_14;
constexpr gpio_num_t kLcdCs        = GPIO_NUM_15;
constexpr gpio_num_t kLcdDc        = GPIO_NUM_2;
constexpr gpio_num_t kLcdRst       = GPIO_NUM_NC;  // no reset line; software reset
constexpr gpio_num_t kLcdBacklight = GPIO_NUM_21;

// --- Touch: XPT2046 on its own SPI3 bus -----------------------------------------
constexpr gpio_num_t kTouchCs   = GPIO_NUM_33;
constexpr gpio_num_t kTouchSclk = GPIO_NUM_25;
constexpr gpio_num_t kTouchMosi = GPIO_NUM_32;
constexpr gpio_num_t kTouchMiso = GPIO_NUM_39;  // input-only pad, fine for MISO
constexpr gpio_num_t kTouchIrq  = GPIO_NUM_36;  // PENIRQ, externally pulled up

// BOOT strap button: the one control that is not on the glass. Used to
// enter touch calibration at runtime.
constexpr gpio_num_t kBootButton = GPIO_NUM_0;

constexpr int kLcdSpiHz   = 40 * 1000 * 1000;
constexpr int kTouchSpiHz = 2 * 1000 * 1000;  // XPT2046 tops out around 2.5 MHz
constexpr int kTouchPressureMin = 400;  // untouched reads 2..192, presses 1483+

// --- Light-dependent resistor ---------------------------------------------------
// ADC1 channel 6 (GPIO 34, input only), top of a divider fed from 3V3.
constexpr int  kLdrAdcChannel = 6;
constexpr bool kLdrInverted   = false;

// --- RGB status LED -------------------------------------------------------------
// Active high on this board.
constexpr gpio_num_t kLedR = GPIO_NUM_4;
constexpr gpio_num_t kLedG = GPIO_NUM_16;
constexpr gpio_num_t kLedB = GPIO_NUM_17;

// --- Geometry and orientation --------------------------------------------------
// MADCTL after the init sequence is 0x08 (BGR only), and this panel is wired with
// its column order reversed, so the picture only comes out the right way round
// when an odd number of MX/MY/MV is set — exactly the four rotations TFT_eSPI
// lists for an ILI9341: 0x48 (MX), 0x28 (MV), 0x88 (MY), 0xE8 (MV|MX|MY).
// Portrait used 0x48. Landscape needs MV (it is what puts the 320-px native row
// axis on the framebuffer's X), and under MV the other two odd-parity entries
// have MX and MY *equal*, not complementary: MX alone is 0x68, which is not a
// rotation but the mirror image of 0xE8.
//   true:  MV|MX|MY -> 0xE8 — what this build ships: native left edge of the
//                      glass at the top, text upright and reading left to right
//   false: MV only   -> 0x28, the same picture turned 180°
constexpr bool kUpsideDown = true;
constexpr bool kSwapXY  = true;
constexpr bool kMirrorX = kUpsideDown;  // MX
constexpr bool kMirrorY = kUpsideDown;  // MY
// The ILI9341 init table sets the BGR bit itself (MADCTL comes out 0x08), so the
// element order here only has to agree with the original build: RGB.
constexpr bool kRgbOrderBgr = false;

constexpr bool kTouchSwapXY  = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;

// The ADC keeps the glass's *native portrait* axes under the landscape
// framebuffer: raw X walks the 240-count column axis and raw Y the 320-count row
// axis, so with MV set the framebuffer's X is driven by raw Y and its Y by raw X.
// That is transposed, and MX/MY (both set, see kUpsideDown) reverse both, which
// is why the pairs below are the measured edges handed over high-first.
//
// Ranges are 12-bit counts from held corner presses on this glass (office
// project): x 560..3530 at native columns 0..239, y 320..3665 at native rows
// 0..319.
constexpr bool kTouchTransposed = true;
constexpr int kTouchRawXMin = 3665;
constexpr int kTouchRawXMax = 320;
constexpr int kTouchRawYMin = 3530;
constexpr int kTouchRawYMax = 560;

constexpr int kNativeW = 240;  // the glass, as the panel addresses it
constexpr int kNativeH = 320;
constexpr int kWidth   = kNativeH;  // the framebuffer, as this code draws it
constexpr int kHeight  = kNativeW;

}  // namespace board
