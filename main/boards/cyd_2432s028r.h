#pragma once
#include "driver/gpio.h"

// CYD ESP32-2432S028R: ESP32-WROOM-32, 4 MB flash, no PSRAM, 2.8" 320x240
// ILI9341, resistive XPT2046 on its own SPI bus, LDR on ADC1, RGB LED.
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

constexpr gpio_num_t kLcdMosi      = GPIO_NUM_13;
constexpr gpio_num_t kLcdMiso      = GPIO_NUM_12;
constexpr gpio_num_t kLcdSclk      = GPIO_NUM_14;
constexpr gpio_num_t kLcdCs        = GPIO_NUM_15;
constexpr gpio_num_t kLcdDc        = GPIO_NUM_2;
constexpr gpio_num_t kLcdRst       = GPIO_NUM_NC;  // software reset only
constexpr gpio_num_t kLcdBacklight = GPIO_NUM_21;

constexpr gpio_num_t kTouchCs   = GPIO_NUM_33;
constexpr gpio_num_t kTouchSclk = GPIO_NUM_25;
constexpr gpio_num_t kTouchMosi = GPIO_NUM_32;
constexpr gpio_num_t kTouchMiso = GPIO_NUM_39;  // input-only pad
constexpr gpio_num_t kTouchIrq  = GPIO_NUM_36;  // PENIRQ, pulled up on the PCB

constexpr gpio_num_t kBootButton = GPIO_NUM_0;  // enters touch calibration

constexpr int kLcdSpiHz         = 40'000'000;
constexpr int kTouchSpiHz       = 2'000'000;  // the XPT2046 stops at ~2.5 MHz
constexpr int kTouchPressureMin = 400;        // idle 2..192, presses 1483+

constexpr int  kLdrAdcChannel = 6;  // ADC1 ch6 = GPIO34, top of a 3V3 divider
constexpr bool kLdrInverted   = false;

constexpr gpio_num_t kLedR = GPIO_NUM_4;
constexpr gpio_num_t kLedG = GPIO_NUM_16;
constexpr gpio_num_t kLedB = GPIO_NUM_17;

// Landscape is MADCTL 0xE8: MV puts the 320-px row axis on X, MX|MY put the
// native left edge at the top. MV alone (0x28) is the same picture rotated 180°.
constexpr bool kUpsideDown = true;
constexpr bool kSwapXY  = true;
constexpr bool kMirrorX = kUpsideDown;
constexpr bool kMirrorY = kUpsideDown;
constexpr bool kRgbOrderBgr = false;  // the ILI9341 init table sets BGR itself

constexpr bool kTouchSwapXY  = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;

// Raw X is the 320-count axis, raw Y the 240-count one; MX|MY reverse both, so
// the ranges below are that glass's measured edges, high-first.
constexpr bool kTouchTransposed = true;
constexpr int kTouchRawXMin = 3665;
constexpr int kTouchRawXMax = 320;
constexpr int kTouchRawYMin = 3530;
constexpr int kTouchRawYMax = 560;

constexpr int kNativeW = 240;
constexpr int kNativeH = 320;
constexpr int kWidth   = kNativeH;
constexpr int kHeight  = kNativeW;

}  // namespace board
