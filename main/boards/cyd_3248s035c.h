#pragma once
#include "driver/gpio.h"

// Sunton ESP32-3248S035C: ESP32-WROOM-32, 4 MB flash, no PSRAM, 320x480 ST7796,
// capacitive GT911 on I2C1, LDR, RGB LED. Never run on glass.
//
// Boards sold as "3248S035C" also exist resistively with an ILI9486, which puts
// the XPT2046 on the LCD bus and caps it at 2.5 MHz. Check on arrival: a GT911
// answers on I2C at 0x5D and 0x14.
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

constexpr gpio_num_t kLcdSclk      = GPIO_NUM_14;
constexpr gpio_num_t kLcdMosi      = GPIO_NUM_13;
constexpr gpio_num_t kLcdMiso      = GPIO_NUM_12;
constexpr gpio_num_t kLcdCs        = GPIO_NUM_15;
constexpr gpio_num_t kLcdDc        = GPIO_NUM_2;
constexpr gpio_num_t kLcdRst       = GPIO_NUM_NC;  // tied to the board reset
constexpr gpio_num_t kLcdBacklight = GPIO_NUM_27;

constexpr gpio_num_t kI2cSda   = GPIO_NUM_33;
constexpr gpio_num_t kI2cScl   = GPIO_NUM_32;
constexpr gpio_num_t kTouchIrq = GPIO_NUM_21;
constexpr gpio_num_t kTouchRst = GPIO_NUM_25;  // the GT911 needs the reset pulse
constexpr int kTouchI2cPort = 1;

constexpr gpio_num_t kBootButton = GPIO_NUM_0;  // enters touch calibration

constexpr int kLcdSpiHz = 40'000'000;  // the vendor runs 80
constexpr int kI2cHz    = 400'000;

constexpr int  kLdrAdcChannel = 6;  // ADC1 ch6 = GPIO34, rises with light
constexpr bool kLdrInverted   = false;

constexpr gpio_num_t kLedR = GPIO_NUM_4;
constexpr gpio_num_t kLedG = GPIO_NUM_16;
constexpr gpio_num_t kLedB = GPIO_NUM_17;

constexpr bool kSwapXY      = true;
constexpr bool kMirrorX     = true;
constexpr bool kMirrorY     = false;
constexpr bool kRgbOrderBgr = true;  // wired BGR; RGB swaps red and blue

constexpr bool kTouchSwapXY  = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;

// Placeholders in the glass's portrait axes, 0-479 by 0-319.
constexpr bool kTouchTransposed = true;
constexpr int kTouchRawXMin = 0;
constexpr int kTouchRawXMax = 479;
constexpr int kTouchRawYMin = 319;
constexpr int kTouchRawYMax = 0;

constexpr int kNativeW = 320;
constexpr int kNativeH = 480;
constexpr int kWidth   = kNativeH;
constexpr int kHeight  = kNativeW;

}  // namespace board
