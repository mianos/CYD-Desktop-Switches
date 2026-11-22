#pragma once
#include <cstdint>

// ST7789 panel, PWM backlight and CST816D touch. The panel has no reset line and
// the board has no RGB status LED, so setLed() is a no-op here.
namespace display {

// Brings up the backlight, panel and touch. Touch is best-effort: an absent or
// unresponsive controller is logged but never stops the panel.
void init();

void setBrightness(int percent);               // 0-100
void setLed(uint8_t r, uint8_t g, uint8_t b);  // no-op on this board

// Pushes one horizontal band [y0, y1) of an RGB565 framebuffer to the panel.
// The buffer holds board::kWidth * (y1 - y0) pixels. It is byte-swapped in
// place (the panel expects big-endian RGB565 over SPI) and returns only once
// the transfer has finished, so it is safe to reuse the buffer afterwards.
void flush(int y0, int y1, uint16_t* fb);

// Reads one raw CST816D sample in the glass's native axes. Returns true when
// the controller reports a touch; `strength` is the controller's own pressure
// figure, or 0 when it does not supply one.
bool readTouch(uint16_t* x, uint16_t* y, uint16_t* strength);

}  // namespace display
