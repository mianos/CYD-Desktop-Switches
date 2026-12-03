#pragma once

#include <string>

#include "SettingsBase.h"

// Site-specific broker: define PANEL_MQTT_SERVER in main/local_settings.h, which
// is git-ignored and optional.
#if defined(__has_include)
#  if __has_include("local_settings.h")
#    include "local_settings.h"
#  endif
#endif

#ifndef PANEL_MQTT_SERVER
#  define PANEL_MQTT_SERVER ""
#endif

// Base topic, MQTT client id and hostname; max 32 characters.
#ifndef PANEL_SENSOR_NAME
#  define PANEL_SENSOR_NAME "bedroom"
#endif

// Persisted by settingsbase; the initialisers below are the fallback for keys
// that are missing or unreadable.
struct Settings : SettingsBase {
    std::string mqttServer = PANEL_MQTT_SERVER;
    int         mqttPort   = 1883;
    std::string mqttUser;
    std::string mqttPass;
    std::string sensorName = PANEL_SENSOR_NAME;

    int autoDim     = 1;   // 0 pins the backlight at brightCeil
    int brightCeil  = 80;  // %
    int brightFloor = 6;   // %
    int lightPollS  = 1;   // seconds between light samples

    // Night window, minutes after midnight; nightFrom == nightTo disables it.
    int nightFrom  = 1290;  // 21:30
    int nightTo    = 420;   // 07:00
    int nightLevel = 6;     // %

    explicit Settings(NvsStorageManager& nvs) : SettingsBase(nvs) {
        field("mqtt_server",  mqttServer);
        field("mqtt_port",    mqttPort);
        field("mqtt_user",    mqttUser);
        field("mqtt_pass",    mqttPass);
        field("sensor_name",  sensorName);
        field("auto_dim",     autoDim);
        field("bright_ceil",  brightCeil);
        field("bright_floor", brightFloor);
        field("light_poll_s", lightPollS);
        field("night_from",   nightFrom);
        field("night_to",     nightTo);
        field("night_level",  nightLevel);
        load();
    }
};
