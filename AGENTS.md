# AGENTS.md — briefing for a fresh session

Read this before touching anything. It carries the parts of the previous
conversation that are not in the code, and is honest about what is proven and
what is not.

## What this is

Two touch panels from one tree: a bedside control panel in the main bedroom and
the office panel the project grew out of. The bedroom unit is a CYD 3.5"
(ESP32-3248S035C, classic ESP32); the office unit is a **Waveshare
ESP32-S3-Touch-LCD-2**. `TARGET` picks the board and Kconfig follows it — see
`main/boards/`.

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

**Verified on the Waveshare S3 board:** display, touch calibration, backlight
dimming, the camera light meter, button hit testing, Wi-Fi provisioning, MQTT,
both OTA directions including the rollback window, and `/healthz`. That unit is
provisioned as `bedroom` on `131.84.1.63`.

**The swap has been carried out.** The S3 module's ceramic antenna measures
about -80 dBm on a bedside table and costs about a second per press, so that
board is now the office panel and the bedroom panel is the 2.8" CYD
(ESP32-2432S028R) — a properly matched WROOM antenna, at the cost of the camera
(the on-board LDR replaces it as the light meter), the PSRAM and the screen. The
S3 is flashed, renamed `office` and carrying the office config (DESK, LIGHT,
UP/STOP/DOWN). The CYD is flashed and boots, and its touch, display geometry and
LDR are all working, but it still needs provisioning and a corner calibration.

A 3.5" 3248S035C header exists too but has never run: its pins come from the
Sunton BSP and its touch ranges are placeholders.

Still guesses, on both boards:

1. **The lux figure is invented.** `kLuxTable` exists twice, once per light
   sensor, and each is valid only at the exposure and frame size beside it —
   change either and it has to be refitted. `level` (0-100 mean) is the
   trustworthy half; `lux` is decoration until it is compared against a meter.

2. **The firmware server is slow.** ~25 KB/s, single-threaded, so a deploy takes
   a minute or two.

3. **The office panel has not been moved or provisioned.** It still carries the
   `bedroom` identity. Re-provision it as `office` before the CYD comes up as
   `bedroom` — two panels on one base topic collide.

## Devices the user named

| Thing | Control | Known? |
|---|---|---|
| "my side lamp" | Zigbee switch via `zigbridge` | `0xDE62`, `Endpoint:1` |
| "TJ's side lamp" | Zigbee switch via `zigbridge` | `0xC71F`, `Endpoint:1` |
| Blinds | Tuya curtain motor, same as office: `EF00/0401` 0/1/2 | `0xFE45`, `Endpoint:1` |
| Aircon | Tasmota IR blaster `irbed`, IRHVAC | `cmnd/irbed/IRHVAC` |
| Fan | Zigbee switch via `zigbridge` | `0x519F`, `Endpoint:1` |

`bedroom-config.local.json` holds these and is the file `deploy.sh` pushes. The
aircon blaster was offline (no ARP, DHCP, ping or LWT) as of the last check, so
its buttons did nothing — verify it before blaming the panel.

The office values, for shape only — they are a *different* motor and lamp and
must not be copied in: `0xB6FC` desk lamp, `0x5149` blind, `cmnd/officelight/POWER`.

**The panel does not build aircon frames.** Its AIRCON button publishes a bare
`ON`/`OFF` to `nodered/aircon` and the Node-RED Aircon Control flow owns the
frame — mode, temperature, ambient comparison, beep. Only its state dot reads
Tasmota directly (`stat/irbed/RESULT`, path `IRHVAC.Power`), so the display still
follows the unit. Heat/Cool is chosen on the dashboard, not the panel, because it
is a seasonal setting; the choice is retained on `stat/aircon/mode` and restored
at deploy so a restart cannot silently flip the season.

If you ever do build a frame by hand: Tasmota's IRHVAC rejects a partial command
with `{"IRHVAC":"Wrong Vendor, Mode or FanSpeed"}`. It wants the whole state
every time — Vendor, Mode, Power, Temp, FanSpeed and SwingH — even for "off", and
`On`/`Off` capitalised, not `ON`. `SwingH:"On"` is silently rewritten to `Auto`.

**Dashboard groups must be `width: "12"`.** The page is a 12-unit grid and groups
wider or narrower than it do not stack: they land beside each other and the page
reads as scattered. Full width puts each group on its own row, in `order`.

**The dashboard node type is `ui_ui_control`, not `ui_control`.** This instance runs
node-red-dashboard 3.6.6, which registers `ui_ui_control`. A node with the wrong
type is silently kept in the flow file but aborts the deploy of the *whole* tab:
every mqtt-in in it goes deaf and every widget disappears from the dashboard,
while the editor still shows them. Symptom to recognise: `inject` on a node in
that tab returns "Not Found" while the same call works elsewhere. Check incoming
node types with the MCP `get-node-info` before using one.

**Do not poll aircon state with an empty `cmnd/irbed/IRHVAC`.** On this build an
empty payload is rejected with `{"IRHVAC":"Wrong Vendor, Mode or FanSpeed"}`
rather than reporting, so a per-minute query fills the console with errors and
returns nothing. The panel has no `query` on AIRCON: the dot flips optimistically
on press and follows `RESULT` from the dashboard, the RF remote and voice, all of
which go through the flow.

**Readout buttons.** A button with `"show": "state"` draws its live state value in
place of its label, never lights, and is used for temperatures. It still needs a
`publish` (the parser requires one) even though pressing does nothing useful;
point it at a topic nobody listens to. Values are taken through `cfg::scalarText`,
so numbers render as `%g`.

Panel button labels: a toggle reserves width for its ON/OFF badge, so four
buttons across 320 px leaves a long label about 30 px and it overflows. Two or
three per row, and keep labels short.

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

`main/Board.h` only selects a board; the pins, geometry, orientation and touch
ranges live in `main/boards/<board>.h`, from Waveshare's ESP-IDF demo and the
Sunton BSP respectively, not from guesswork. Specific traps:

- **Boards differ in capability, not just pins.** `BOARD_HAS_CAMERA`,
  `BOARD_HAS_LDR`, `BOARD_HAS_RGB_LED` and `BOARD_PANEL_ST7796` are 0/1 macros
  usable with `#if`. The S3 board has no RGB LED and the CYD has no camera; code
  that assumes either must go through the macro.
- **The CYD's "C" suffix is not trustworthy.** Boards sold as 3248S035C exist
  that are resistive (XPT2046) with an ILI9486, and the stock wiring puts
  XPT2046 on the LCD's SPI bus, capping it at 2.5 MHz — about a second per
  repaint. Check on arrival: a GT911 answers at I2C 0x5D and 0x14.
- **Backlight is LEDC timer 0 / channel 0** (GPIO 1 on the S3 board, 27 on the
  CYD). The camera's XCLK must therefore use timer 1 / channel 1
  (`LightSensor.cpp` does) and the status LED timer 2; the camera driver's
  default is timer 0 / channel 0 and silently reprograms the backlight.
- **Camera SCCB is 21/16, touch I2C is 47/48.** Different buses; IDF v6 needs
  `i2c_master` (the legacy port API is gone) — see `initTouch()`.
- **The S3 panel needs `invert_color(true)`** or the whole picture is a negative;
  the ST7796 does not want it. The CYD is driven in BGR.
- **SPI runs at 40 MHz** deliberately. The vendor demo proves 80 MHz; raise it
  only after a full panel has been proven at 40 on the actual unit.
- The S3 board's console is the Type-C USB-Serial-JTAG with no UART bridge; the
  CYD has a CP2102 and a real UART.

## Design constraints to keep

- **Config is data.** No device-specific C++. A button is `publish.topic` plus
  `on`/`off` (toggle) or `press` (momentary). If a change needs a new field, add
  it to `cfg::parse()` with validation and a default, and document it in
  `Config.h` and the README table.
- **Toggles send an explicit on/off from last known state**, never a bare
  "toggle", so a stale state cannot invert a press.
- **Rendering is banded** (`kBandH` 24) into internal DMA heap. On the S3 board
  PSRAM is for the camera only; on the CYD there is none, so nothing may assume
  it. Do not move the band buffer to PSRAM casually.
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
cd ~/walocal/bedroompanel && ./deploy.sh          # office target (esp32s3)
TARGET=esp32 ./build.sh                            # bedroom target, no deploy yet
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
TARGET=esp32 ./build.sh                      # must stay warning-free in main/
grep -c 'warning:' /tmp/bedroom_build.log
```

Then, on hardware: the boot log's `ST7789 320x240 up, touch ok` /
`ST7796 480x320 up, touch ok` line, a tap that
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
