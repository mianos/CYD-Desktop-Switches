#pragma once
#include "driver/gpio.h"

// Freenove FNK0114N (3.5"): ESP32-WROOM-32E, 4 MB flash, no PSRAM, 320x480
// ST7796, resistive XPT2046 on the display's SPI bus, RGB LED.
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

constexpr gpio_num_t kLcdMosi      = GPIO_NUM_13;
constexpr gpio_num_t kLcdMiso      = GPIO_NUM_12;
constexpr gpio_num_t kLcdSclk      = GPIO_NUM_14;
constexpr gpio_num_t kLcdCs        = GPIO_NUM_15;
constexpr gpio_num_t kLcdDc        = GPIO_NUM_2;
constexpr gpio_num_t kLcdRst       = GPIO_NUM_NC;  // tied to the board reset
constexpr gpio_num_t kLcdBacklight = GPIO_NUM_27;  // not 21 as on the CYD

constexpr gpio_num_t kTouchCs   = GPIO_NUM_33;
constexpr gpio_num_t kTouchSclk = kLcdSclk;
constexpr gpio_num_t kTouchMosi = kLcdMosi;
constexpr gpio_num_t kTouchMiso = kLcdMiso;
constexpr gpio_num_t kTouchIrq  = GPIO_NUM_NC;  // not wired

constexpr gpio_num_t kBootButton = GPIO_NUM_0;  // enters touch calibration

constexpr int kLcdSpiHz         = 40'000'000;  // the vendor runs 80
constexpr int kTouchSpiHz       = 2'000'000;   // the XPT2046 stops at ~2.5 MHz
constexpr int kTouchPressureMin = 400;

constexpr gpio_num_t kLedR = GPIO_NUM_22;  // not 4 as on the CYD
constexpr gpio_num_t kLedG = GPIO_NUM_16;
constexpr gpio_num_t kLedB = GPIO_NUM_17;

constexpr bool kSwapXY      = true;
constexpr bool kMirrorX     = false;  // mirroring this panel renders text backwards
constexpr bool kMirrorY     = false;
constexpr bool kRgbOrderBgr = false;

constexpr bool kTouchSwapXY  = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;

// Placeholders: measure this glass with the four-corner calibration.
constexpr bool kTouchTransposed = false;
constexpr int kTouchRawXMin = 200;
constexpr int kTouchRawXMax = 3900;
constexpr int kTouchRawYMin = 200;
constexpr int kTouchRawYMax = 3900;

constexpr int kNativeW = 320;
constexpr int kNativeH = 480;
constexpr int kWidth   = kNativeH;
constexpr int kHeight  = kNativeW;

}  // namespace board
