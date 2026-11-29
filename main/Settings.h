#pragma once

#include <string>

#include "SettingsBase.h"

// The broker host is site-specific, so it is not committed. Put the real one in
// main/local_settings.h (git-ignored) as
//
//     #define PANEL_MQTT_SERVER "mqtt.example.com"
//
// and every build on this machine picks it up. Without that file the compiled-in
// default is empty, so a fresh clone has to be given a broker before it can join.
#if defined(__has_include)
#  if __has_include("local_settings.h")
#    include "local_settings.h"
#  endif
#endif

#ifndef PANEL_MQTT_SERVER
#  define PANEL_MQTT_SERVER ""
#endif

// Device name at first boot. It is the base topic, the MQTT client id and the
// hostname, so two panels in the same house must not share it. Override per
// build in local_settings.h; the stored NVS value wins after that.
#ifndef PANEL_SENSOR_NAME
#  define PANEL_SENSOR_NAME "bedroom"
#endif

// Bedroom-panel settings schema — persistence lives in mianesp's settingsbase.
// Member initialisers are the compiled-in defaults; missing or unparseable NVS
// config falls back to them (logged).
//
// Only the things the panel cannot work without live here: where the broker is,
// what to call itself, and how the glass behaves in the dark. Everything the
// panel *shows and does* is described by the JSON config (see Config.h), which is
// stored separately in NVS so it can be replaced over MQTT without touching
// these fields.
struct Settings : SettingsBase {
    std::string mqttServer = PANEL_MQTT_SERVER;  // main/local_settings.h, not in git
    int         mqttPort   = 1883;
    std::string mqttUser   = "";
    std::string mqttPass   = "";
    std::string sensorName = PANEL_SENSOR_NAME;

    // Backlight. The panel sits beside a bed, so the ceiling is what the user
    // chose and the floor is how dim it may fall at night; the camera decides
    // where in between. autoDim can be turned off to pin brightness at ceiling.
    int  autoDim    = 1;    // 1 = the camera dims the glass, 0 = pin at brightCeil
    int  brightCeil = 80;   // % — ordinary daytime level
    int  brightFloor = 6;   // % — dark room, still readable
    int  lightPollS = 1;    // camera sample interval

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
        load();
    }
};
