# Copy to main/local_settings.h (git-ignored) and edit. main/Settings.h includes
# that file if it exists; without it the compiled-in broker is empty, so the
# panel builds and boots but never joins anything.
#pragma once

// Where the broker lives. The server is LAN-only, so a dot-local or LAN name is
// usually right; the panel resolves it through the router's DNS.
#define PANEL_MQTT_SERVER "mqtt.example.com"

// The device name is normally set per build instead, because it differs between
// two panels of the same board: BOARD=cyd ./build.sh sets "bedroom",
// BOARD=freenove sets "tjbed". Uncomment to override it for every build on this
// machine.
// #define PANEL_SENSOR_NAME "bedroom"
