#pragma once

// One header per panel in main/boards/; the Kconfig option selects exactly one.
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
