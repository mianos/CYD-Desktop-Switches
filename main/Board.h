#pragma once

// Board selection. There is one header per panel under main/boards/ and the
// Kconfig choice below picks exactly one; everything board-specific (pins,
// geometry, orientation, touch calibration, which peripherals exist at all)
// lives in that header, and the rest of the firmware only ever reads it.
//
// Two panels are supported and they are deliberately different machines: the
// Waveshare ESP32-S3-Touch-LCD-2 in the office, which has the camera and the
// 16 MB part, and a Sunton ESP32-3248S035C in the bedroom, which trades both
// for a far better antenna and a light-dependent resistor already on the
// board. The bedroom is the room the panel has to work in from across it, so
// it gets the WROOM module; see boards/cyd_3248s035c.h.
//
// Capability macros, all 0/1, so they can be used with #if as well as constexpr:
//   BOARD_PANEL_ST7796   panel controller is an ST7796 rather than an ST7789
//   BOARD_HAS_CAMERA     a DVP camera is fitted and doubles as a light meter
//   BOARD_HAS_LDR        a light-dependent resistor is fitted instead
//   BOARD_HAS_RGB_LED    an RGB status LED is fitted
#include "sdkconfig.h"

#if defined(CONFIG_PANEL_BOARD_CYD_3248S035C)
#include "boards/cyd_3248s035c.h"
#elif defined(CONFIG_PANEL_BOARD_WAVESHARE_S3_LCD2)
#include "boards/waveshare_s3_lcd2.h"
#else
#error "No panel board selected: menuconfig > Bedroom panel > Board"
#endif
