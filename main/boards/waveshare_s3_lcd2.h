#pragma once
#include "driver/gpio.h"

// Waveshare ESP32-S3-Touch-LCD-2: ESP32-S3R8, 8 MB PSRAM, 16 MB flash, 2" 240x320
// ST7789 IPS, CST816D touch, OV2640 header, no RGB LED.
#define BOARD_PANEL_ST7789 1
#define BOARD_PANEL_ST7796 0
#define BOARD_PANEL_ILI9341 0
#define BOARD_TOUCH_I2C_CST816S 1
#define BOARD_TOUCH_I2C_GT911 0
#define BOARD_TOUCH_XPT2046 0
#define BOARD_LED_ACTIVE_LOW 0
#define BOARD_HAS_CAMERA 1
#define BOARD_HAS_LDR 0
#define BOARD_HAS_RGB_LED 0

namespace board {

constexpr gpio_num_t kLcdSclk      = GPIO_NUM_39;
constexpr gpio_num_t kLcdMosi      = GPIO_NUM_38;
constexpr gpio_num_t kLcdMiso      = GPIO_NUM_40;
constexpr gpio_num_t kLcdCs        = GPIO_NUM_45;
constexpr gpio_num_t kLcdDc        = GPIO_NUM_42;
constexpr gpio_num_t kLcdRst       = GPIO_NUM_NC;  // tied to the board reset
constexpr gpio_num_t kLcdBacklight = GPIO_NUM_1;

constexpr gpio_num_t kI2cSda = GPIO_NUM_48;  // touch and IMU
constexpr gpio_num_t kI2cScl = GPIO_NUM_47;

constexpr gpio_num_t kTouchIrq = GPIO_NUM_NC;  // presence is polled instead
constexpr gpio_num_t kTouchRst = GPIO_NUM_NC;
constexpr int kTouchI2cPort = 0;

// Camera, light meter only.
constexpr gpio_num_t kCamPwdn  = GPIO_NUM_17;
constexpr gpio_num_t kCamReset = GPIO_NUM_NC;
constexpr gpio_num_t kCamXclk  = GPIO_NUM_8;
constexpr gpio_num_t kCamSiod  = GPIO_NUM_21;  // SCCB, separate from the touch bus
constexpr gpio_num_t kCamSioc  = GPIO_NUM_16;
constexpr gpio_num_t kCamY9    = GPIO_NUM_2;
constexpr gpio_num_t kCamY8    = GPIO_NUM_7;
constexpr gpio_num_t kCamY7    = GPIO_NUM_10;
constexpr gpio_num_t kCamY6    = GPIO_NUM_14;
constexpr gpio_num_t kCamY5    = GPIO_NUM_11;
constexpr gpio_num_t kCamY4    = GPIO_NUM_15;
constexpr gpio_num_t kCamY3    = GPIO_NUM_13;
constexpr gpio_num_t kCamY2    = GPIO_NUM_12;
constexpr gpio_num_t kCamVsync = GPIO_NUM_6;
constexpr gpio_num_t kCamHref  = GPIO_NUM_4;
constexpr gpio_num_t kCamPclk  = GPIO_NUM_9;

constexpr gpio_num_t kLedR = GPIO_NUM_NC;  // no RGB LED fitted
constexpr gpio_num_t kLedG = GPIO_NUM_NC;
constexpr gpio_num_t kLedB = GPIO_NUM_NC;

constexpr gpio_num_t kBootButton = GPIO_NUM_0;  // enters touch calibration

constexpr int kLcdSpiHz = 40'000'000;  // the vendor runs 80
constexpr int kI2cHz    = 400'000;

// Portrait glass, landscape framebuffer: swap the axes and mirror X.
constexpr bool kSwapXY      = true;
constexpr bool kMirrorX     = true;
constexpr bool kMirrorY     = false;
constexpr bool kRgbOrderBgr = false;

constexpr bool kTouchSwapXY  = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;

// Measured on this panel: raw Y runs along screen X, raw X down screen Y.
constexpr bool kTouchTransposed = true;
constexpr int kTouchRawXMin = 5;
constexpr int kTouchRawXMax = 315;
constexpr int kTouchRawYMin = 220;
constexpr int kTouchRawYMax = 5;

constexpr int kNativeW = 240;
constexpr int kNativeH = 320;
constexpr int kWidth   = kNativeH;
constexpr int kHeight  = kNativeW;

}  // namespace board
