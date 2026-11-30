#pragma once

// Copy to main/local_settings.h (git-ignored). Without it the broker is empty and
// the panel never joins.

#define PANEL_MQTT_SERVER "mqtt.example.com"

// Build.sh sets this per board (NAME=); uncomment to override for every build.
// #define PANEL_SENSOR_NAME "bedroom"
