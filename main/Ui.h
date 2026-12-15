#pragma once

#include <array>
#include <atomic>
#include <string>

#include "Config.h"

class MqttClient;  // mqttwrapper

namespace ui {

// Six affine coefficients mapping raw touch to screen pixels.
using TouchMap = std::array<float, 6>;

// tapTopic, when set, receives one message per press.
void init(const cfg::UiConfig& config, MqttClient* mqtt,
          std::atomic<bool>* wifiUp, std::atomic<bool>* mqttUp,
          std::string tapTopic = "", std::string baseTopic = "");

// Renders, then runs the touch/MQTT loop. Never returns.
void run();

// False when the board header's measured ranges are still mapping the glass.
bool calibration(TouchMap& out);

}  // namespace ui
