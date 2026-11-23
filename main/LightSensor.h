#pragma once

#include <atomic>
#include <cstdint>

#include <functional>
#include <string>

// The board's camera, used as an ambient-light meter.
//
// The panel is a bedside one, so a photodiode would have been another part to
// wire and another hole in the case. The OV2640 is already on a header and only
// needs one small grey frame every half-minute: mean luma is the reading, and
// the frame is dropped on the floor afterwards.
//
// Caveats worth knowing before trusting the number:
//   * a camera's is not a calibrated lux meter — the sensor's gamma, exposure
//     and AGC all move the mean, and a bright window in frame lifts it. It is
//     good enough to tell "dark room", "lamp on" and "daylight", which is what
//     the automation needs, and the curve below is a guess until it is fitted
//     against a real meter.
//   * the camera's AGC will hold the mean roughly constant if left on its own,
//     so exposure is fixed (or the reading drifts with the scene rather than
//     with the light). See frameSink().
namespace lightsensor {

// Mean grey in 0-255 from the last frame. level() is the same thing as a
// 0-100 percentage for the UI and MQTT.
struct Reading {
    bool  valid = false;
    float mean = 0;      // 0-255
    int   level = 0;     // 0-100
    int   lux = 0;       // rough estimate, for the log only
};

// Brings the camera up. Returns false when it is absent or PSRAM is off — the
// rest of the panel then works exactly as it did, at the configured brightness.
bool init();

// Samples once and updates the cached reading. Blocking for up to one frame
// (~100 ms); safe to call from the caller's own task.
bool sample();

const Reading& last();

// Called with every new reading, from the sampling task.
void setCallback(std::function<void(const Reading&)> cb);

// Samples every `seconds` and publishes the reading through the callback.
// Never returns.
void run(const int* pollSeconds);

// 0-100 target backlight for the current reading, e.g. 12 in the dark and 100
// in daylight. Compares against `floor`/`ceiling`, the range the user asked for.
int brightnessFor(int floor, int ceiling);

// --- Aiming preview ----------------------------------------------------------
//
// A small grey thumbnail of what the camera sees, so it can be pointed at the
// room and the taped LEDs checked. One downsampled copy per frame; shown for a
// few seconds at a time from cmnd/<name>/cam and sampled every second while up.
constexpr int kPreviewW = 40;
constexpr int kPreviewH = 30;

void setPreview(bool on, uint32_t seconds = 30);
bool previewActive();
// Copies the latest thumbnail and bumps `seq`. False when there is none yet.
bool previewFrame(uint8_t* out, uint32_t* seq);

}  // namespace lightsensor
