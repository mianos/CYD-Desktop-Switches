#pragma once

#include <atomic>
#include <string>

#include "Config.h"

class MqttClient;  // from mqttwrapper

namespace ui {

// Hands the UI its (JSON-derived) configuration and the objects it acts on.
// wifiUp / mqttUp are shared flags updated elsewhere; the UI only reads them
// for the status bar. The UI never talks to a specific device: everything it
// publishes comes out of `config`.
void init(const cfg::UiConfig& config, MqttClient* mqtt,
          std::atomic<bool>* wifiUp, std::atomic<bool>* mqttUp,
          std::string tapTopic = "");

// Renders the control surface and runs the touch/MQTT loop. Never returns.
void run();

// The touch map this unit is actually using: the six affine coefficients fitted
// from its own four corner presses, which live in NVS rather than in the board
// header. Returns false when the header's measured ranges are still doing the
// mapping (a fresh unit, or one whose NVS was wiped) — the only way to tell those
// two apart from outside, and the reason /healthz reports them.
bool calibration(float out[6]);

}  // namespace ui
