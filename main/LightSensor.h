#pragma once

#include <atomic>
#include <cstdint>

#include <functional>
#include <string>

// Ambient light from the board's camera or LDR, whichever BOARD_HAS_* selects.
// Neither is a lux meter: `level` is trustworthy, `lux` is a fitted guess.
namespace lightsensor {

struct Reading {
    bool  valid = false;
    float mean = 0;   // 0-255
    int   level = 0;  // 0-100
    int   lux = 0;    // rough estimate
};

// False when the board has no usable sensor; everything else still works.
bool init();

// One sample; up to ~100 ms on the camera path.
bool sample();

const Reading& last();

// Called from the sampling task on every new reading.
void setCallback(std::function<void(const Reading&)> cb);

// Samples every `*pollSeconds` and never returns.
void run(const int* pollSeconds);

// 0-100 backlight target for the current reading.
int brightnessFor(int floor, int ceiling);

// Thumbnail of the camera image, for aiming it; absent on LDR boards.
constexpr int kPreviewW = 40;
constexpr int kPreviewH = 30;

void setPreview(bool on, uint32_t seconds = 30);
bool previewActive();
bool previewFrame(uint8_t* out, uint32_t* seq);  // false until one exists

}  // namespace lightsensor
