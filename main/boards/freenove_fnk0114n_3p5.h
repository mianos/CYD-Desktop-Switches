#pragma once
#include "driver/gpio.h"

// Freenove ESP32 Display FNK0114N (3.5"): ESP32-WROOM-32E, 4 MB flash, no PSRAM,
// 3.5" 320x480 ST7796 with a resistive XPT2046 touch, a three-pin RGB LED and an
// SD slot. TJ's bedside panel.
//
// Pins come from Freenove's own TFT_eSPI setup for this exact model
// (Libraries/FNK0114N_3.5inch_ST7796/TFT_eSPI_Setups_v1.4.zip), not from the
// generic Docs pin table, which omits the backlight and touch entirely.
//
// Two things here are not obvious and cost a flash each to learn:
//   * the backlight is GPIO 27, not 21 as on the classic CYD. Everything else
//     about the panel can init "successfully" while the glass stays dark.
//   * the XPT2046 is on the *display's* SPI bus (HSPI/SPI2) sharing MOSI/MISO/SCLK,
//     with only its own chip select. It is not on a bus of its own.
#define BOARD_PANEL_ST7789 0
#define BOARD_PANEL_ST7796 1
#define BOARD_PANEL_ILI9341 0
#define BOARD_TOUCH_I2C_CST816S 0
#define BOARD_TOUCH_I2C_GT911 0
#define BOARD_TOUCH_XPT2046 1
#define BOARD_TOUCH_SHARES_LCD_BUS 1
#define BOARD_LED_ACTIVE_LOW 0
#define BOARD_HAS_CAMERA 0
#define BOARD_HAS_LDR 0
#define BOARD_HAS_RGB_LED 1

namespace board {

// --- Display: ST7796 on HSPI (SPI2) ---------------------------------------------
constexpr gpio_num_t kLcdMosi      = GPIO_NUM_13;
constexpr gpio_num_t kLcdMiso      = GPIO_NUM_12;
constexpr gpio_num_t kLcdSclk      = GPIO_NUM_14;
constexpr gpio_num_t kLcdCs        = GPIO_NUM_15;
constexpr gpio_num_t kLcdDc        = GPIO_NUM_2;
constexpr gpio_num_t kLcdRst       = GPIO_NUM_NC;  // tied to the board reset
constexpr gpio_num_t kLcdBacklight = GPIO_NUM_27;  // LEDC dimmed, active high

// --- Touch: XPT2046 sharing the display bus -------------------------------------
constexpr gpio_num_t kTouchCs   = GPIO_NUM_33;
constexpr gpio_num_t kTouchSclk = kLcdSclk;   // shared lines
constexpr gpio_num_t kTouchMosi = kLcdMosi;
constexpr gpio_num_t kTouchMiso = kLcdMiso;
constexpr gpio_num_t kTouchIrq  = GPIO_NUM_NC;  // not wired; presence comes from pressure

// BOOT strap button: the one control that is not on the glass. Used to
// enter touch calibration at runtime.
constexpr gpio_num_t kBootButton = GPIO_NUM_0;

constexpr int kLcdSpiHz   = 40 * 1000 * 1000;  // vendor runs 80; 40 until proven
constexpr int kTouchSpiHz = 2 * 1000 * 1000;   // XPT2046 tops out around 2.5 MHz
constexpr int kTouchPressureMin = 400;         // untouched reads low, presses read high

// --- RGB status LED -------------------------------------------------------------
// Red is GPIO 22 on this board, not 4 as on the CYD.
constexpr gpio_num_t kLedR = GPIO_NUM_22;
constexpr gpio_num_t kLedG = GPIO_NUM_16;
constexpr gpio_num_t kLedB = GPIO_NUM_17;

// --- Geometry and orientation --------------------------------------------------
// Portrait glass, landscape framebuffer. Unlike the other panels this one needs
// no X mirror: with it set the text renders backwards.
constexpr bool kSwapXY  = true;
constexpr bool kMirrorX = false;
constexpr bool kMirrorY = false;
constexpr bool kRgbOrderBgr = false;

constexpr bool kTouchSwapXY  = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;

// Full-range placeholders: the ADC's real edges have to be measured on this glass
// by pressing the four corners. Nothing here is calibrated yet.
constexpr bool kTouchTransposed = false;
constexpr int kTouchRawXMin = 200;
constexpr int kTouchRawXMax = 3900;
constexpr int kTouchRawYMin = 200;
constexpr int kTouchRawYMax = 3900;

constexpr int kNativeW = 320;  // the glass, as the panel addresses it
constexpr int kNativeH = 480;
constexpr int kWidth   = kNativeH;  // the framebuffer, as this code draws it
constexpr int kHeight  = kNativeW;

}  // namespace board
