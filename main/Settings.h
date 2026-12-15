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
    // LDR mapping floor, percent. 0 lux maps here instead of to the old 6%;
    // set on the panel's settings page and persisted in NVS.
    int         minBrightness = 30;

    explicit Settings(NvsStorageManager& nvs) : SettingsBase(nvs) {
        field("mqtt_server",  mqttServer);
        field("mqtt_port",    mqttPort);
        field("mqtt_user",    mqttUser);
        field("mqtt_pass",    mqttPass);
        field("sensor_name",  sensorName);
        field("min_brightness", minBrightness);
        load();
    }
};
