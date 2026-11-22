#pragma once
#include "driver/gpio.h"

// Waveshare ESP32-S3-Touch-LCD-2 (SKU 29667): ESP32-S3R8, 8 MB PSRAM, 16 MB
// flash, 2" 240x320 ST7789 IPS panel, CST816D capacitive touch, QMI8658 IMU,
// OV2640/OV5640 camera interface.
//
// Pins come from Waveshare's own ESP-IDF demo (05_lvgl_camera) in the
// ESP32-S3-Touch-LCD-2-Demo package, not from guesswork. The board has no RGB
// status LED — the CYD had one, this one does not, so display::setLed() is a
// no-op here and the status is carried on the glass only.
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

constexpr int kLcdSpiHz = 40 * 1000 * 1000;
constexpr int kI2cHz    = 400 * 1000;

// --- Geometry and orientation --------------------------------------------------
// The glass is portrait 240x320; this firmware draws a landscape 320x240
// framebuffer, exactly as the office panel does, so the row/button layout in
// Ui.cpp carries over unchanged.
//
// The ST7789 has no reversed column order (the CYD's ILI9341 did), so the
// rotation is the plain one: swap the axes and mirror X. portrait would be
// `swap_xy = false, mirror_x = true`.
constexpr bool kSwapXY  = true;
constexpr bool kMirrorX = true;
constexpr bool kMirrorY = false;

// The CST816D reports in the glass's own portrait axes and needs its own
// correction on top of the panel's. Set these on the unit if a press lands
// mirrored or transposed; display::readTouch() applies panel mirroring itself,
// so only the touch-specific mismatch belongs here.
constexpr bool kTouchSwapXY  = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;

constexpr int kNativeW = 240;  // the glass, as the panel addresses it
constexpr int kNativeH = 320;
constexpr int kWidth   = kNativeH;  // the framebuffer, as this code draws it
constexpr int kHeight  = kNativeW;

}  // namespace board
