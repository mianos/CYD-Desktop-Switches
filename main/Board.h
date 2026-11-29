#pragma once

// Board selection. There is one header per panel under main/boards/ and the
// Kconfig choice below picks exactly one; everything board-specific (pins,
// geometry, orientation, touch calibration, which peripherals exist at all)
// lives in that header, and the rest of the firmware only ever reads it.
//
// Three panels are supported. The Waveshare ESP32-S3-Touch-LCD-2 in the office
// has the camera and a 16 MB part; the two CYD boards are ESP32-WROOM machines
// that trade both for a far better antenna and an on-board LDR. The bedroom is
// the room the panel has to work in from across it, so it gets a WROOM.
//
// Capability macros, all 0/1, so they can be used with #if as well as constexpr:
//   BOARD_PANEL_ST7789   panel controller is an ST7789
//   BOARD_PANEL_ST7796   ... an ST7796
//   BOARD_PANEL_ILI9341  ... an ILI9341
//   BOARD_TOUCH_XPT2046  touch is a resistive XPT2046 on its own SPI bus
//   BOARD_HAS_CAMERA     a DVP camera is fitted and doubles as a light meter
//   BOARD_HAS_LDR        a light-dependent resistor is fitted instead
//   BOARD_HAS_RGB_LED    an RGB status LED is fitted
#include "sdkconfig.h"

#if defined(CONFIG_PANEL_BOARD_FREENOVE_FNK0114N_3P5)
#include "boards/freenove_fnk0114n_3p5.h"
#elif defined(CONFIG_PANEL_BOARD_CYD_2432S028R)
#include "boards/cyd_2432s028r.h"
#elif defined(CONFIG_PANEL_BOARD_CYD_3248S035C)
#include "boards/cyd_3248s035c.h"
#elif defined(CONFIG_PANEL_BOARD_WAVESHARE_S3_LCD2)
#include "boards/waveshare_s3_lcd2.h"
#else
#error "No panel board selected: menuconfig > Bedroom panel > Board"
#endif
