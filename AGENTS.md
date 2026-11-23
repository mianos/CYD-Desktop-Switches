# AGENTS.md — briefing for a fresh session

Read this before touching anything. It carries the parts of the previous
conversation that are not in the code, and is honest about what is proven and
what is not.

## What this is

A bedside control panel for the main bedroom, on a **Waveshare
ESP32-S3-Touch-LCD-2**. It replaces an office panel built on a CYD
("Cheap Yellow Display", ESP32-2432S028R).

- **Office panel (reference, working, deployed):**
  `~/.cline/data/workspaces/chat/cyd-display-test` — ESP32, ILI9341, XPT2046,
  mono RGB LED, no PSRAM. Its git history and README are the source of the
  design; the state/config safety notes below were learned there, mostly the
  hard way.
- **This project:** the same config-as-data firmware ported to the new board,
  plus a camera light meter and OTA pull.

The user is Robert. Another household member, TJ, has a lamp on the panel. The
room's gear is ordinary MQTT/Zigbee/Tasmota kit hung off a `zigbridge` (Zigbee2MQTT
over Tasmota) and Node-RED.

## The Mac is not a build host

Robert does not want this project built on the MacBook — the fans spin up and it
is annoying. **Everything happens on esp-builder over ssh.** The Mac is only for
reading the panel's serial log (`/dev/cu.usbmodem14401`) and checking `/healthz`.

The checkout lives at `~/walocal/bedroompanel` on esp-builder, with the bare repo
at `~/walocal/bedroompanel.git`. There is deliberately no Mac checkout.

## Status — read carefully

**Done and verified:** project copied to `~/walocal/bedroompanel`, hardware layer
ported (ST7789, CST816D, backlight, camera pins), `idf.py build` completes for
`esp32s3` with no warnings in `main/`, image is 1.45 MiB in a 3.75 MiB slot.

**Not yet done — no hardware has been touched:**

1. **Nothing has been flashed.** The board may not even be in hand. Do not claim
   the display, touch, camera or Wi-Fi work until the user reports it.
2. **Touch is calibrated on this unit** (2026-11-23) and the mapping in
   `main/Ui.cpp` holds the measured values. The CST816D's axes come out
   transposed against the panel: raw Y spans the 320-px axis left-to-right, raw
   X spans the 240-px axis top-to-bottom *backwards*. Corner presses read
   `(215,13) (198,309) (38,8) (10,310)` and map to `(8,18) (311,43) (16,198)
   (308,223)` after correction — inside the frame at every corner, and the outer
   ~6 px is clamped because the presses land slightly inboard. A different board
   or a reflowed panel needs the four corners doing again.
3. **The lux figure is invented, and doubly anchored.** `kLuxTable` in
   `LightSensor.cpp` is valid only at the exposure and frame size next to it
   (200 / 96x96) — changing either shifts the mean, as the size change already
   did (81 -> 167 for the same room). Refit the table whenever they move. It has
   never been compared against a meter; `level` (0-100 mean grey) is the
   trustworthy half and `lux` is decoration until it is calibrated.

4. **No firmware HTTP server exists on esp-builder yet** (see Deploy). A
   `python3 -m http.server` on the Mac works and was used to verify pull OTA,
   but it is single-threaded and managed about 25 KB/s — expect a real server
   on esp-builder to be much quicker.
5. **The device IDs are placeholders.** See the table below.

## Devices the user named

| Thing | Control | Known? |
|---|---|---|
| "my side lamp" | Zigbee switch via `zigbridge` | **address unknown** — `0xAAAA` |
| "TJ's side lamp" | Zigbee switch via `zigbridge` | **address unknown** — `0xBBBB` |
| Blinds | Tuya curtain motor, same as office: `EF00/0401` 0/1/2 | **address unknown** — `0xCCCC` |
| Aircon | Node-RED (a flow, not a device) | **topic unknown** — assumed `cmnd/aircon/POWER` |
| Fan | "another zigbee switch" — **not yet bought or paired** | **address unknown** — `0xDDDD`, and may not exist yet |

The office values, for shape only — they are a *different* motor and lamp and
must not be copied in: `0xB6FC` desk lamp, `0x5149` blind, `cmnd/officelight/POWER`.

Zigbee payload shape (from the office build, believed unchanged):

```json
{"Device":"0xAAAA","send":{"Power":"On"}}      // toggle
{"Device":"0xAAAA","read":{"Power":1}}         // query
{"Device":"0xCCCC","Write":{"EF00/0401":0}}    // blind: 0 up, 1 stop, 2 down
```

State comes back in `tele/zigbridge/SENSOR` under `ZbReceived.<addr>.Power`.
**The aircon wants checking**: if the Node-RED flow is not Tasmota-shaped, the
`stat/aircon/RESULT` state path and the `ON`/`OFF` payloads are both wrong.

Fill the real values in `bedroom-config.local.json` (git-ignored) and push it;
leave `main/default_config.json` on placeholders.

## Layout intent

Seven buttons in three auto rows: the two lamps on top (most used, nearest the
pillow edge), blinds in the middle, aircon and fan at the bottom. Landscape,
320x240, same framebuffer geometry as the office panel, so `Ui.cpp`'s row/button
layout carried over untouched.

Possible additions the user mentioned or would likely want, in rough order:

- the ambient light reading on screen (`tele/<name>/light`, cheap: a payload-less
  readout row), and/or a "night mode" that drops `bright_floor` on a schedule;
- the IMU (QMI8658, already on I2C0) to wake the panel on pick-up and sleep it
  face-down — it is present and unused;
- battery level (the board has a charge circuit and an ADC divider).

## Hardware notes that are easy to get wrong

Pin map, orientation and camera pins live in `main/Board.h` and come from
Waveshare's own ESP-IDF demo, not from guesswork. Specific traps:

- **No RGB LED.** The CYD had one; `display::setLed()` is a no-op here and the
  UI still calls it. Do not "restore" it by driving random pins.
- **Backlight is GPIO 1 on LEDC timer 0 / channel 0.** The camera's XCLK must
  therefore use timer 1 / channel 1 (`LightSensor.cpp` does); the camera driver's
  default is timer 0 / channel 0 and silently reprograms the backlight.
- **Camera SCCB is 21/16, touch I2C is 47/48.** Different buses; IDF v6 needs
  `i2c_master` (the legacy port API is gone) — see `initTouch()`.
- **Panel needs `invert_color(true)`** or the whole picture is a negative.
- **SPI runs at 40 MHz** deliberately. The vendor demo proves 80 MHz; raise it
  only after a full panel has been proven at 40 on the actual unit.
- The board's console is the Type-C USB-Serial-JTAG; there is no UART bridge.

## Design constraints to keep

- **Config is data.** No device-specific C++. A button is `publish.topic` plus
  `on`/`off` (toggle) or `press` (momentary). If a change needs a new field, add
  it to `cfg::parse()` with validation and a default, and document it in
  `Config.h` and the README table.
- **Toggles send an explicit on/off from last known state**, never a bare
  "toggle", so a stale state cannot invert a press.
- **Rendering is banded** (`kBandH` 24) into internal DMA heap. PSRAM is for the
  camera only; do not move the band buffer there casually.
- Comments explain *why*, in prose, and are worth keeping accurate. The office
  project's comments are the record of several dead ends.

## Gotchas that have already bitten

- **`sensor_name` doubles as hostname and is capped at 32 chars** (`main.cpp`).
  Longer aborts the boot, because `wifimanager` calls `esp_netif_set_hostname()`
  through `ESP_ERROR_CHECK`. It is also why `CONFIG_LWIP_DHCP_OPTIONS_LEN=128`:
  the DHCP request carries the name twice, and the 69-byte default fits 14
  characters. A too-long name associates and then never leases.
- **MQTT inbound buffer is raised to 4096.** A ~1.2 KB config push would
  otherwise be dropped by esp-mqtt's 1024-byte default before any handler sees
  it, leaving a connected-looking dead panel.
- **`mqttwrapper` cannot unregister a handler**, so a config push ends in a
  restart; the UI registers exactly one handler per distinct state topic.
- **A bad stored config must never brick the panel**: `loadUiConfig()` falls back
  to the firmware default and logs. Keep that property.
- **Wi-Fi credentials get wiped after 30 minutes with no IP** (`wifiWatchdogTask`).
  Patient on purpose, but it makes a DHCP problem look like a router problem.
- `settingsbase` has `field()` overloads for `std::string` and `int` only — a
  `bool` member will not compile. `auto_dim` is an `int` for that reason.
- **Every mianesp dependency tracks `version: main`**, so upstream moves under
  the build. It already did: `webserver` was split and WiFi routes moved to a
  new `wifiwebserver` component mid-session, which broke `PanelWebServer` until
  it derived from `WifiWebServer` with a `WifiWebContext`. Expect that again;
  consider pinning to a commit if a build must stay reproducible.
- Capturing a `static` local in a lambda trips `-Werror` here; the light callback
  reaches `g_mqtt`/`g_settings` instead of capturing.

## Deploy

One command, on the builder:

```bash
ssh esp-builder
cd ~/walocal/bedroompanel && ./deploy.sh
```

`deploy.sh` builds, copies the image into `~/firmware`, and publishes
`cmnd/bedroom/ota` with the LAN URL via `tools/publish_ota.py`, which follows
`stat/bedroom/OTA` and exits non-zero if the image is not accepted. Images are
served by `~/firmware/serve.sh` on port 8000, restarted from cron at boot.

The push path also works from the builder and is the escape hatch when pull
cannot be used (see the HTTP flag below):

```bash
./build.sh ota bedroom.mianos.com
```

Host facts worth not rediscovering:

- **The Mac has IDF v6.0.1, the builder v6.0.3**, so a Mac build is a different
  binary. `sdkconfig` is git-ignored and regenerated per host.
- **Plain-HTTP OTA needs `CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP=y`** — in
  `sdkconfig.defaults` for exactly that reason. v6.0.3 defaults it *off* (v6.0.1
  defaulted it on, which masked this on the Mac). If a panel is running an image
  built without it, pull fails with `Plain HTTP needs CONFIG_...` and the fix is
  one USB flash or a `POST /firmware` push — the push path does not use
  `esp_https_ota`, so it still works.
- The server is single-threaded, about 25 KB/s. A deploy takes a minute or two.
- Both the broker and the firmware server are LAN-only.
- `git push builder main` from a clone updates the bare repo; nothing pushes to
  GitHub.

## Verify before saying something works

```bash
./build.sh                                   # must stay warning-free in main/
grep -c 'warning:' /tmp/bedroom_build.log
```

Then, on hardware: the boot log's `ST7789 320x240 up, touch ok` line, a tap that
logs `tap '<label>'` for the button it visibly landed on, a `tele/bedroom/light`
reading that moves when a lamp does, and an OTA that rolls back when the image is
deliberately broken.

Verified so far on the unit in hand: display, touch calibration, camera, button
hit testing (taps on MY LAMP and UP resolved to those buttons with the right
topic and payload), Wi-Fi provisioning, MQTT to `mqtt2.mianos.com`, both OTA
directions including the rollback window, and `/healthz`. The panel is
provisioned, on `bedroom.mianos.com` (`131.84.1.63`), and running `ota_1`.

Known rough edge: before the first state arrives, a toggle press sends `off`,
because `isOn` starts false. On a lamp that is already off the first press looks
like nothing happened. The connect-time query fixes it within a second of MQTT
coming up; a better fix is an "unknown state" that sends `on` — or just sends
both, which is what the lamp's own state toggle wants.
