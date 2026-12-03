#pragma once
#include <cstdint>
#include <optional>

// Panel, backlight, touch and status LED; main/boards/ says which of each.
namespace display {

// Best effort: an absent or unresponsive touch controller only logs.
void init();

void setBrightness(int percent);               // 0-100
int currentBrightness();
void setLed(uint8_t r, uint8_t g, uint8_t b);  // no-op without an RGB LED

// Sends band [y0, y1) of a board::kWidth-wide RGB565 buffer and waits for the
// transfer. The buffer is byte-swapped in place, so it is dead afterwards.
void flush(int y0, int y1, uint16_t* fb);

struct Touch {
    uint16_t x = 0, y = 0;      // the glass's native axes
    uint16_t pressure = 0;      // 0 when the controller reports none
};

// Empty when the glass is not being touched.
std::optional<Touch> readTouch();

}  // namespace display
