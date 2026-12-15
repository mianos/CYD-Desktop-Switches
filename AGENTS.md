# AGENTS.md — briefing for a fresh session

Read this before touching anything. It carries the parts of the previous
conversation that are not in the code, and is honest about what is proven and
what is not.

## What this is

Three touch panels from one tree: the bedside panel in the main bedroom, a second
one on TJ's side of the same bed, and the office panel the project grew out of.
`BOARD=cyd|freenove|sunton|office` picks which one an image is built for — it
sets the target SoC, the build directory, the sdkconfig and the Kconfig board
choice, see `build.sh` and the table in `README.md`. One header per board lives
in `main/boards/`.

- **bedroom** — CYD 2.8" (ESP32-2432S028R, classic ESP32, ILI9341, XPT2046).
- **tjbed** — Freenove FNK0114N 3.5" (ESP32, ST7796, XPT2046 on the LCD's bus).
- **office** — Waveshare ESP32-S3-Touch-LCD-2 (ST7789 IPS, CST816D, camera).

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
at `~/walocal/bedroompanel.git` as the `builder` remote and GitHub
(`origin`, `mianos/CYD-Desktop-Switches`) as the public one. There is deliberately
no Mac checkout.

## Status — read carefully

**All four boards build from this tree with `BOARD=<board> ./build.sh`** — cyd,
freenove, office and sunton, each from its own generated sdkconfig. The sunton
one compiled for the first time when the switch was added; it has still never run.

**All three panels run `be3a2de`** (shared-LDR brightness with the per-panel
Min brightness slider, restored brightness slider/AUTO and the room-light
`keep_bright` rule, 2026-12-15) and report
`touch_cal: "fitted"`, so every glass has a calibration in NVS and the gear path
has been used on each. Flashing is per panel — `BOARD=` picks the image, the
host picks the unit — so "did you flash them" has three answers and this is the
record of all of them. The forced brightness override is RAM-only: every reflash
returns the panels to the shared LDR on MQTT.

**Brightness is driven by the shared APDS9960 (`ldr3`) on MQTT, not by anything
panel-local.** All panels subscribe to `tele/ldr/lux`; `levelForLux()` in
`main.cpp` maps its `lux` field logarithmically from the per-panel
`min_brightness` floor (default 30) to 80%. `cmnd/<name>/brightness {"level": n}`
still forces a level and `-1` returns to the LDR; every change publishes to
`stat/<name>/bright` with
source `ldr`, `keep_bright`, `forced` or `boot`. The config's `keep_bright` list
names buttons whose ON state holds the backlight at `CONFIG_PANEL_BRIGHTNESS`
instead of following the LDR; the bedrooms list `["Rob Lamp", "TJ LAMP", "LIGHT"]`
and the office lists `["LIGHT"]` only (the `DESK` lamp is deliberately not in
it), so the room light being on stops the dimming.
The onboard LDR and camera are no longer read, `LightSensor.cpp` is gone, and
there is no night window, `auto_dim`, `bright_ceil`/`bright_floor`,
`tele/<name>/light`, or `cmnd/panels/night`. The ldr3 publishes every 60 s by
default, so a fresh boot sits at `CONFIG_PANEL_BRIGHTNESS` (80%) until the first
message.

**The second page is a settings page, reachable from the glass.** Tapping
anywhere in the status bar to the left of the MQTT/WIFI indicators (or holding
the status bar) opens it: brightness slider,
Min brightness slider, AUTO (LDR), CALIBRATE TOUCH and BACK. The brightness slider
forces a level via `cmnd/<name>/brightness`; Min brightness writes `min_brightness`
(1-80, NVS-persisted); AUTO sends `-1` to return to the LDR / `keep_bright`
rules. NIGHT and the local sensor brightness logic remain gone. Calibration
returns by itself after the fourth press; BOOT still starts it directly, which
is the only way in on a panel whose touch is too far out to hit the status bar.

**The bedroom CYD is in service as `bedroom` on `131.84.1.81`:** display, touch
(button hit testing), shared-LDR brightness, Wi-Fi provisioning, MQTT
and both OTA directions are working, and it has been running the panel's normal
UI for days. **Its touch was calibrated on the glass on 2026-12-01** and the
response went from "a press lands roughly right" to reliable, so the fitted map,
not the header's ranges, is what this unit uses:

```
cal_a  0.0009   cal_b -0.0894   cal_c 330.3273
cal_d -0.0684   cal_e -0.0005   cal_f 262.5855
```

Those are this unit's, not the board's — a second CYD needs its own four presses.
They are printed by `GET /healthz` (with `"touch_cal": "fitted"`) precisely
because NVS is the only place they otherwise exist and a chip erase would take
them. If that happens, re-run the BOOT calibration rather than typing them in;
they are the record, not a restore path.

**The colours were wrong on this board and are fixed.** The CYD's header
declared it as an ST7789, which is the Waveshare's controller, so `initPanel()`
applied that panel's `invert_color(true)` and the whole UI came out as a
negative: cream background, magenta toggles. It now says `BOARD_PANEL_ILI9341`
and the picture is right. The pre-port project in the office is the reference for
what this glass wants.

**TJ's Freenove 3.5" is in service as `tjbed` on `131.84.1.13`** (the `tjbed`
name is in NVS; the compiled default is only a factory fallback).

**The office S3 board** is flashed, renamed `office` and carrying the desk
config. The swap is complete: the S3 module's ceramic antenna measures about
-80 dBm on a bedside table and costs about a second per press, so it went to the
office and the bedrooms got WROOM-shaped boards.

A 3.5" 3248S035C header (`BOARD=sunton`) exists and compiles but has never run:
its pins come from the Sunton BSP and its touch ranges are placeholders.

Still guesses, on all boards:

1. **The lux-to-brightness curve is a fixed guess.** `levelForLux()` maps 0 lux
   to 30% and 100,000 lux to 80% on a log scale. The 6% floor was unreadable on
   the glass at night; 30% is the readable floor, still to be judged in use.

2. **The firmware server is slow.** ~25 KB/s, single-threaded, so a deploy takes
   a minute or two.

## Devices the user named

| Thing | Control | Known? |
|---|---|---|
| "my side lamp" | Zigbee switch via `zigbridge` | `0xDE62`, `Endpoint:1` |
| "TJ's side lamp" | Zigbee switch via `zigbridge` | `0xC71F`, `Endpoint:1` |
| Blinds | Tuya curtain motor, same as office: `EF00/0401` 0/1/2 | `0xFE45`, `Endpoint:1` |
| Aircon | Tasmota IR blaster `irbed`, IRHVAC | `cmnd/irbed/IRHVAC` |
| Fan | Zigbee switch via `zigbridge` | `0x519F`, `Endpoint:1` |

`bedroom-config.local.json` holds these and is the file pushed to
`cmnd/bedroom/config`. `irbed` is the IR bridge in use; `irbridge`, `ir2`, `ir3`
and `irlounge` have been offline for weeks and still hold retained LWTs, so a
"last seen" that looks stale may be one of those rather than the bridge.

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

**The office overhead is Node-RED's, not the panel's.** The LIGHT button only
publishes `ON`/`OFF` to `cmnd/officelight/POWER`. The `office2 light control` flow
lights the room for presence while it is dark outside. Pressing `ON` opens a
30-minute hold in which the gate publishes nothing, so neither a radar
"cleared" nor the outdoor reading crossing the threshold can undo it. Pressing
`OFF` never holds: it clears any hold and immediately runs the normal
presence+dark decision, so the light comes back on in a dark occupied room. A
30 s tick re-runs the decision at expiry, which is what still leaves an empty
room dark. Exported as `nodered/office-light-control.json`.

The gate answers on `cmnd/officelight/Power` — lowercase P. Tasmota matches the
command case-insensitively, but MQTT topics are case-sensitive, so the gate's
own traffic never arrives on the `cmnd/officelight/POWER` input that treats
everything as a person. Without the split the gate re-opens its own window and
the light never turns off.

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

**An mqtt-in node with `"inputs": 1` never subscribes.** Hand-written JSON picks
it up from a copy-paste; the node loads without an error, the editor shows it
wired, and it receives nothing while every other mqtt-in in the same tab works.
Set `"inputs": 0`. A topic that arrives under `mosquitto_sub` but never reaches
Node-RED is this, not the broker.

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

- the shared LDR lux reading on screen (a payload-less readout row);
- the IMU (QMI8658, already on I2C0) to wake the panel on pick-up and sleep it
  face-down — it is present and unused;
- battery level (the board has a charge circuit and an ADC divider).

## Hardware notes that are easy to get wrong

`main/Board.h` only selects a board; the pins, geometry, orientation and touch
ranges live in `main/boards/<board>.h`, from Waveshare's ESP-IDF demo and the
Sunton BSP respectively, not from guesswork. Specific traps:

- **Boards differ in capability, not just pins.** `BOARD_HAS_CAMERA`,
  `BOARD_HAS_LDR`, `BOARD_HAS_RGB_LED` and `BOARD_PANEL_ST7796` are 0/1 macros
  usable with `#if`. The S3 board has no RGB LED and the CYD has no camera. The
  board LDR/camera are not used for brightness any more (the shared MQTT LDR is).
- **The CYD's "C" suffix is not trustworthy.** Boards sold as 3248S035C exist
  that are resistive (XPT2046) with an ILI9486, and the stock wiring puts
  XPT2046 on the LCD's SPI bus, capping it at 2.5 MHz — about a second per
  repaint. Check on arrival: a GT911 answers at I2C 0x5D and 0x14.
- **Backlight is LEDC timer 0 / channel 0** (GPIO 1 on the S3 board, 21 on the
  CYD, 27 on the Freenove — the Freenove's 27 cost a dark screen once when the
  CYD's 21 was assumed). The status LED uses timer 2. If the camera is ever
  re-enabled its XCLK must take timer 1 / channel 1; the camera driver's default
  is timer 0 / channel 0 and silently reprograms the backlight.
- **Camera SCCB is 21/16, touch I2C is 47/48.** Different buses; IDF v6 needs
  `i2c_master` (the legacy port API is gone) — see `initTouch()`.
- **`invert_color(true)` belongs to the ST7789 only.** The Waveshare's IPS panel
  comes up inverted and the vendor BSP undoes it; the ILI9341 and the ST7796 do
  not want it. `initPanel()` keys it on `BOARD_PANEL_ST7789` for that reason —
  and because the CYD was once declared an ST7789 it got the call, which is what
  turned its dark UI into a cream-and-magenta negative. If a panel looks like a
  photo negative, check the declared controller before the palette.
- **Declare the controller, not the nearest thing.** The CYD is an ILI9341; the
  pre-port project in the office drove the same glass through
  `esp_lcd_new_panel_ili9341` with `LCD_RGB_ELEMENT_ORDER_RGB` and no invert
  call, and that is the reference when a colour question comes up.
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
- **Comments are one line, and mostly absent.** Keep one only where a reader
  would otherwise be surprised: a pin that is not the obvious one, a protocol
  shape, an order that matters. No narrative, no restating the code, no "we" or
  "you", no explaining why the design is nice. If it needs two sentences, it is
  either a code change or it should be deleted.
- **Idiomatic C++20, no C habits.** `static_cast` not C casts, `nullptr` not
  `NULL`, `std::optional`/`std::pair` instead of out-parameters, `enum class`,
  `std::array` instead of raw arrays, `'` in large literals. `-Werror` is on, so
  the compiler settles every argument about implicit conversions.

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
  `bool` member will not compile. Settings now hold only MQTT/name strings and ints.
- **Every mianesp dependency tracks `version: main`**, so upstream moves under
  the build. It already did: `webserver` was split and WiFi routes moved to a
  new `wifiwebserver` component mid-session, which broke `PanelWebServer` until
  it derived from `WifiWebServer` with a `WifiWebContext`. Expect that again;
  consider pinning to a commit if a build must stay reproducible.
- Capturing a `static` local in a lambda trips `-Werror` here; the light callback
  reaches `g_mqtt`/`g_settings` instead of capturing.

## Deploy

Two entry points, both on the builder. `BOARD` picks what to compile, `PANEL`
picks which panel is told to update:

```bash
ssh esp-builder
cd ~/walocal/bedroompanel
BOARD=cyd ./deploy.sh                  # build the CYD image, push it to `bedroom`
BOARD=freenove PANEL=tjbed ./deploy.sh # ... to `tjbed`
BOARD=cyd ./build.sh ota <host>        # build and POST /firmware, no MQTT
```

`deploy.sh` builds, copies the image into `~/firmware`, and publishes
`cmnd/<panel>/ota` with the LAN URL via `tools/publish_ota.py`, which follows
`stat/<panel>/OTA` and exits non-zero if the image is not accepted. Images are
served by `~/firmware/serve.sh` on port 8000, restarted from cron at boot.

The push path (`POST /firmware` with the `.bin`) also works and is the escape
hatch when pull cannot be used (see the HTTP flag below):

```bash
BOARD=cyd ./build.sh ota bedroom.mianos.com
```

Host facts worth not rediscovering:

- **The Mac has IDF v6.0.1, the builder v6.0.3**, so a Mac build is a different
  binary. `sdkconfig.<board>` is git-ignored and regenerated from
  `sdkconfig.defaults` + `sdkconfig.defaults.<target>` + `sdkconfig.board-<board>`
  on the first build of each board on each host, so the board choice is never a
  menuconfig session someone forgot to write down.
- **`PROJECT_VER` is passed on every build.** cmake resolves it at configure
  time, so before this an incremental build kept reporting the commit that first
  configured the directory — `/firmware` said `ca370dd` while running a later
  image. Don't remove it; it is what makes "did the push land" answerable.
- **Plain-HTTP OTA needs `CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP=y`** — in
  `sdkconfig.defaults` for exactly that reason. v6.0.3 defaults it *off* (v6.0.1
  defaulted it on, which masked this on the Mac). If a panel is running an image
  built without it, pull fails with `Plain HTTP needs CONFIG_...` and the fix is
  one USB flash or a `POST /firmware` push — the push path does not use
  `esp_https_ota`, so it still works.
- The server is single-threaded, about 25 KB/s. A deploy takes a minute or two.
- Both the broker and the firmware server are LAN-only.
- **Two remotes, and they are not mirrors of each other by accident.** `origin`
  is `git@github.com:mianos/CYD-Desktop-Switches.git` — the public home, the repo
  the pre-port project already lived in. `builder` is the bare repo on
  esp-builder (`~/walocal/bedroompanel.git`), which is what the checkout on the
  builder pushes to so the LAN has a copy. `git push origin main && git push
  builder main` is the full update; pushing one and not the other is how the two
  drift.
- **`main` replaced the pre-port history rather than descending from it.** The
  two trees share no commits — this project was ported by copying files — so the
  old line is kept on the `pre-port` branch (last commit `f57653a`, "Say what the
  panel is aimed at...") and `main` was force-pushed over it. Anything that
  wants the original office firmware is on that branch, not in the reflog.

## Verify before saying something works

```bash
BOARD=cyd ./build.sh                       # must stay warning-free in main/
grep -c 'warning:' /tmp/panel_build_cyd.log
```

Then, on hardware: the boot log's controller line (`ILI9341 320x240 up, touch
ok` on the CYD, `ST7796 480x320 up` on the Freenove, `ST7789 ...` on the S3), a
tap that logs `tap '<label>'` for the button it visibly landed on, a
`stat/<name>/bright` source changing to `ldr` after a `tele/ldr/lux` message,
and an OTA that rolls back when the image is deliberately broken.

Verified on the CYD in service: display, button hit testing, the shared-LDR
brightness, serial and ESP-Touch provisioning, MQTT to `mqtt2.mianos.com`,
both OTA directions including the rollback window, and `/healthz`. It is
`bedroom` on `131.84.1.105`, and `/firmware` is the quickest way to see which
image it is actually running.

Known rough edge: before the first state arrives, a toggle press sends `off`,
because `isOn` starts false. On a lamp that is already off the first press looks
like nothing happened. The connect-time query fixes it within a second of MQTT
coming up; a better fix is an "unknown state" that sends `on` — or just sends
both, which is what the lamp's own state toggle wants.
