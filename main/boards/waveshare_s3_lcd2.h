#pragma once
#include "driver/gpio.h"

// Waveshare ESP32-S3-Touch-LCD-2 (SKU 29667): ESP32-S3R8, 8 MB PSRAM, 16 MB
// flash, 2" 240x320 ST7789 IPS panel, CST816D capacitive touch, QMI8658 IMU,
// OV2640/OV5640 camera interface. Office panel.
//
// Pins come from Waveshare's own ESP-IDF demo (05_lvgl_camera) in the
// ESP32-S3-Touch-LCD-2-Demo package, not from guesswork.
//
// The radio is this board's weak point: the S3 module carries a ceramic chip
// antenna with no keep-out, and it measures about -80 dBm on a bedside table.
// That is why it is the office panel now and the bedroom gets a WROOM instead.
// The board has no RGB status LED either, so display::setLed() stays a no-op
// here and the status is carried on the glass only.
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

// --- Display: ST7789 over SPI2 -------------------------------------------------
// The panel has no reset line (tied to the board's own reset), and unlike the
// CYD there is a real MISO pin. 40 MHz is a deliberately conservative clock for
// first bring-up: the vendor demo runs 80 MHz, and this can go back up to 80
// once a full panel has been proven at 40 on the actual unit.
constexpr gpio_num_t kLcdSclk      = GPIO_NUM_39;
constexpr gpio_num_t kLcdMosi      = GPIO_NUM_38;
constexpr gpio_num_t kLcdMiso      = GPIO_NUM_40;
constexpr gpio_num_t kLcdCs        = GPIO_NUM_45;
constexpr gpio_num_t kLcdDc        = GPIO_NUM_42;
constexpr gpio_num_t kLcdRst       = GPIO_NUM_NC;  // tied to the board reset
constexpr gpio_num_t kLcdBacklight = GPIO_NUM_1;  // LEDC dimmed, active high

// --- Touch: CST816D on I2C0 ---------------------------------------------------
// The touch controller and the QMI8658 IMU share this bus. The camera's SCCB is
// a *separate* pair (21/16, below) driven by the camera driver itself, so the
// two never contend.
constexpr gpio_num_t kI2cSda = GPIO_NUM_48;
constexpr gpio_num_t kI2cScl = GPIO_NUM_47;

// The CST816S/D driver leaves INT and RST unconnected on this board's demo, so
// presence is polled over I2C rather than taken from an IRQ line.
constexpr gpio_num_t kTouchIrq = GPIO_NUM_NC;
constexpr gpio_num_t kTouchRst = GPIO_NUM_NC;
constexpr int kTouchI2cPort = 0;

// --- Camera: OV2640/OV5640 on the 24-pin DVP header ----------------------------
// Used only as an ambient-light meter: a QQVGA grey frame, mean luma, discard.
constexpr gpio_num_t kCamPwdn  = GPIO_NUM_17;
constexpr gpio_num_t kCamReset = GPIO_NUM_NC;   // software reset
constexpr gpio_num_t kCamXclk  = GPIO_NUM_8;
constexpr gpio_num_t kCamSiod  = GPIO_NUM_21;   // SCCB, its own bus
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

// --- Status LED -----------------------------------------------------------------
// The board has no RGB LED at all; the pins are named NC so Display.cpp can take
// their addresses unconditionally.
constexpr gpio_num_t kLedR = GPIO_NUM_NC;
constexpr gpio_num_t kLedG = GPIO_NUM_NC;
constexpr gpio_num_t kLedB = GPIO_NUM_NC;

// BOOT strap button: the one control that is not on the glass. Used to
// enter touch calibration at runtime.
constexpr gpio_num_t kBootButton = GPIO_NUM_0;

constexpr int kLcdSpiHz = 40 * 1000 * 1000;
constexpr int kI2cHz    = 400 * 1000;

// --- Geometry and orientation --------------------------------------------------
// The glass is portrait 240x320; this firmware draws a landscape 320x240
// framebuffer, exactly as the office panel does, so the row/button layout in
// Ui.cpp carries over unchanged.
//
// The ST7789 has no reversed column order (the CYD's ST7789-family parts are
// driven in BGR, this one is RGB), so the rotation is the plain one: swap the
// axes and mirror X. portrait would be `swap_xy = false, mirror_x = true`.
constexpr bool kSwapXY  = true;
constexpr bool kMirrorX = true;
constexpr bool kMirrorY = false;
constexpr bool kRgbOrderBgr = false;

// The CST816D reports in the glass's own portrait axes and needs its own
// correction on top of the panel's. Set these on the unit if a press lands
// mirrored or transposed; display::readTouch() applies panel mirroring itself,
// so only the touch-specific mismatch belongs here.
constexpr bool kTouchSwapXY  = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;

// Raw sample ranges this unit produced when calibrated on a grid, in the
// controller's own axes: rawY runs along screen X, rawX runs down screen Y.
// Ui.cpp maps through these, so they are per-panel, not universal.
// rawY runs along screen X and rawX down screen Y, so this board is transposed
// and the pairs below are already in screen terms: X from rawY low to high, Y
// from rawX high to low.
constexpr bool kTouchTransposed = true;
constexpr int kTouchRawXMin = 5;
constexpr int kTouchRawXMax = 315;
constexpr int kTouchRawYMin = 220;
constexpr int kTouchRawYMax = 5;

constexpr int kNativeW = 240;  // the glass, as the panel addresses it
constexpr int kNativeH = 320;
constexpr int kWidth   = kNativeH;  // the framebuffer, as this code draws it
constexpr int kHeight  = kNativeW;

}  // namespace board
