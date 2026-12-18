#pragma once

#include <string>
#include <vector>

#include <cJSON.h>

// The whole UI is this JSON (default_config.json); the firmware knows no device.
//
//   {
//     "title": "desk",              // status-bar caption, default sensor_name
//     "poll_s": 60,                 // re-send every query this often
//     "rows": [
//       { "height": 64,             // px; 0 shares the leftover height
//         "buttons": [
//           { "label": "LIGHT",
//             "publish": { "topic": "cmnd/light/POWER", "on": "ON", "off": "OFF" },
//             "state":   { "topic": "stat/light/RESULT",
//                          "path": "POWER", "on": ["ON"] },
//             "query":   { "topic": "cmnd/light/Power" } } ] },
//       { "height": 88,
//         "buttons": [
//           { "label": "UP",
//             "publish": { "topic": "cmnd/zigbridge/ZbSend",
//                          "press": "{\"Device\":\"0x5678\",\"Write\":{\"EF00/0401\":0}}" } } ] }
//     ]
//   }
namespace cfg {

// Caps for a malformed or hostile config.
constexpr size_t kMaxRows = 8;
constexpr size_t kMaxButtons = 16;

struct Button {
    std::string label;

    // on/off make a toggle, press makes it momentary.
    std::string topic;
    std::string on, off, press;

    std::string stateTopic, statePath;  // statePath is dot separated
    std::vector<std::string> onValues;  // scalars meaning "on", e.g. {"ON","1","true"}

    // Readout: draws stateText instead of the label and never lights.
    bool showState = false;
    std::string stateText;

    std::string queryTopic, queryPayload;  // sent on connect and every poll_s

    int row = 0, x = 0, y = 0, w = 0, h = 0;  // filled in by ui::init()
    bool isOn = false;

    bool isToggle() const { return press.empty(); }
    bool hasState() const { return !stateTopic.empty(); }
};

struct NightClock {
    bool enabled = false;
    int startMin = -1;
    int endMin = -1;
    int brightness = 5;        // % backlight while the clock is showing
    int wakeTimeoutSec = 10;   // menu stays this long after the last touch
    int idleGraceSec = 60;     // idle before the first clock at night
};

struct UiConfig {
    std::string title;
    int pollSeconds = 60;
    std::vector<int> rowHeights;  // px, 0 = auto
    std::vector<Button> buttons;
    NightClock nightClock;
    // Button labels whose ON state stops the shared-LDR dimming and holds the
    // backlight at the panel's boot brightness (see applyBrightness()).
    std::vector<std::string> keepBright;
};

// False on bad JSON or schema, with `err` set; `out` is then empty.
bool parse(const std::string& json, UiConfig& out, std::string& err);

// Scalar as text; empty for objects, arrays, null and missing values.
std::string scalarText(const cJSON* item);

// main/default_config.json, embedded at build time.
const char* defaultJson();

}  // namespace cfg
