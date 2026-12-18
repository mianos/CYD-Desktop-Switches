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

// Called when any button's ON/OFF state changes (MQTT report or local tap).
void setStateChangedHandler(void (*handler)());

// Keep the settings page's Minimum slider in step with the persisted setting.
void setMinimumBrightness(int percent);
int minimumBrightness();

// True while any button named in keep_bright is ON.
bool keepBright();

// Night clock: full-screen dim clock when idle at night. Any touch wakes the
// menu for the configured wake timeout. force is the daytime test override
// (MQTT cmnd/<name>/night {"force":true}).
bool nightModeActive();
bool nightClockActive();
bool nightForced();
int nightClockBrightness();
void setNightForced(bool force);

// Renders, then runs the touch/MQTT loop. Never returns.
void run();

// Last render wall time, for /healthz while diagnosing latency.
int lastRenderMs();
int renderCount();
int tapsAccepted();
int tapsRejected();
int lastPressMove();
int lastPressSamples();

// False when the board header's measured ranges are still mapping the glass.
bool calibration(TouchMap& out);

}  // namespace ui
