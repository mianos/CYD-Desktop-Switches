# bedroompanel — handover

Written 2026-12-15 for a session picking this up cold. `AGENTS.md` in this repo is
the deep briefing and `README.md` documents the config schema and the boards; this
page is the short version plus what is current today.

## What it is

One ESP-IDF tree, four board variants, three panels in service. A bedside/desk
touch panel: two reading lamps, blinds, aircon, fan, with the layout and the
devices coming from a JSON config — the firmware knows nothing about the house.
Ported from an earlier office CYD project, and that is where the name CYD comes
from.

| `BOARD=` | Machine | Panel | Touch | In service |
|---|---|---|---|---|
| `cyd` (default) | CYD ESP32-2432S028R, ESP32-WROOM | 2.8" 320x240 ILI9341 | XPT2046, own SPI bus | **bedroom** |
| `freenove` | Freenove FNK0114N | 3.5" 320x480 ST7796 | XPT2046 on the LCD bus | **tjbed** |
| `office` | Waveshare ESP32-S3-Touch-LCD-2 | 2" 240x320 ST7789 IPS | CST816D | office desk |
| `sunton` | Sunton ESP32-3248S035C | 3.5" ST7796 | GT911 | **never run** |

## Where everything lives

- **The only checkout** is on esp-builder: `~/walocal/bedroompanel`. There is
  deliberately no Mac checkout.
- Remotes: `builder` = `/home/esp/walocal/bedroompanel.git` (bare repo on the
  same host) and `origin` = `git@github.com:mianos/CYD-Desktop-Switches.git`.
  Push both or the two drift.
- Branch `pre-port` keeps the old office firmware; it shares no history with
  `main`.
- As of 2026-12-12 there is **no ESP-IDF on the Mac at all**; every build is on
  the container. `~/walocal/esp.sh <project>` mirrors a Mac tree and builds with
  6.0.3, but it does not know about `BOARD=`, so for this project build over ssh:
  `ssh esp-builder 'cd ~/walocal/bedroompanel && BOARD=cyd ./build.sh'`.

## Devices (checked 2026-12-15 09:50)

| name | board | address | running | notes |
|---|---|---|---|---|
| `bedroom` | cyd | 131.84.1.81 | `dea9377`, `ota_0` | touch `fitted`, wifi+mqtt up |
| `tjbed` | freenove | 131.84.1.13 | `dea9377`, `ota_0` | touch `fitted`, wifi+mqtt up |
| `office` | office (S3) | office.mianos.com (131.84.1.63) | `dfc8dcf`, `ota_0` | touch `fitted`, wifi+mqtt up |

`curl http://<host>/healthz` prints the identity that matters: `sensor` (the
name in NVS), `config_topic`, the button list, and the touch calibration.

## Build

```sh
ssh esp-builder && cd ~/walocal/bedroompanel
BOARD=cyd ./build.sh            # build-cyd/       sdkconfig.cyd
BOARD=freenove ./build.sh       # build-freenove/  sdkconfig.freenove
BOARD=office ./build.sh         # build-office/    sdkconfig.office
BOARD=sunton ./build.sh         # compiles, never run on glass
```

- The build must stay warning-free in `main/`; `grep -c 'warning:' /tmp/panel_build_<board>.log`.
- `sdkconfig.<board>` is generated from `sdkconfig.defaults` +
  `sdkconfig.defaults.<target>` + `sdkconfig.board-<board>` and is git-ignored;
  never hand-edit it into a commit, the board choice is meant to be in the tree.
- `main/local_settings.h` is git-ignored and holds the broker host. Without it
  the image builds, boots, and joins nothing (guarded by `__has_include`).

## Deploy / flash

`BOARD` picks the image, `PANEL` picks the unit — they are separate because the
image is fetched by the name the panel keeps in NVS.

```sh
BOARD=cyd ./deploy.sh                     # build, publish, tell `bedroom` to pull
BOARD=freenove PANEL=tjbed ./deploy.sh    # the 3.5" panel
BOARD=cyd ./build.sh ota <host>           # push it with POST /firmware instead
```

`deploy.sh` copies the image into `~/firmware`, publishes `cmnd/<panel>/ota` with
a LAN URL, and follows `stat/<panel>/OTA`. Images are served by `~/firmware/serve.sh`
(`python3 -m http.server 8000`, restarted from cron): single-threaded, about
25 KB/s, so a deploy takes a minute or two.

The push path (`POST /firmware`) does not use `esp_https_ota`, which is why it
still works on an image built without the plain-HTTP flag.

Verify with `curl http://<host>/firmware` (running version and partition) before
saying anything worked.

## Current state

- All four boards build warning-free; all three panels run `be3a2de` (shared-LDR
  brightness with the per-panel Min brightness slider, the settings-page brightness
  slider and the room-light `keep_bright` rule, 2026-12-15).
- Brightness follows the shared APDS9960 on MQTT (`tele/ldr/lux`): `levelForLux`
  maps lux logarithmically from each panel's persisted `min_brightness` floor
  (default 30) to 80%. The board
  LDR/camera, night window, floor/ceil/auto_dim settings,
  `tele/<name>/light`, `cmnd/<name>/night` and `cmnd/panels/night` are gone.
  The config's `keep_bright` list is back: the bedrooms list
  `["Rob Lamp", "TJ LAMP", "LIGHT"]` and the office lists `["LIGHT"]` only,
  so the room light being ON holds the backlight at `CONFIG_PANEL_BRIGHTNESS`
  instead of dimming on the shared LDR. `cmnd/<name>/brightness {"level": n}`
  still forces a level; `-1` returns to the LDR / `keep_bright` rules, and
  `stat/<name>/bright` reports source `ldr`, `keep_bright`, `forced` or `boot`.
  Each panel's Min brightness slider sets `min_brightness` (1-80, default 30) in
  NVS; `/healthz` reports it as `min_brightness`.
- The ldr3 publishes every 60 s by default, so a fresh boot sits at
  `CONFIG_PANEL_BRIGHTNESS` (80%) until the first `tele/ldr/lux` message.
- Touch is calibrated on every panel; the response is printed by `/healthz`.
  Re-run the BOOT calibration rather than typing those numbers back after a chip
  erase — they are the record, not a restore path.
- The forced brightness override is RAM-only: **every reflash returns a panel to
  the shared LDR on MQTT**. Old NVS brightness/night keys are ignored.
- The settings page is reachable from the glass (tap the status bar left of the
  MQTT/WIFI indicators, or hold the status bar): brightness slider, Min
  brightness slider, AUTO (LDR),
  CALIBRATE TOUCH and BACK; calibration can be left by itself after the fourth
  press. Brightness forces a level, Min brightness sets the LDR floor, and AUTO returns
  the panel to the LDR / `keep_bright` rules.

## Traps that have already cost time

- An `mqtt-in` node with `"inputs": 1` never subscribes. It loads, shows wired,
  receives nothing. Must be `0`.
- Node type is `ui_ui_control` on node-red-dashboard 3.6.6, not `ui_control`; the
  wrong type is kept in the flow file and silently aborts the deploy of the whole
  tab — every mqtt-in in it goes deaf.
- Dashboard groups must be `width: "12"`; anything narrower does not stack.
- `sensor_name` is the hostname and is capped at 32 characters; longer aborts the
  boot. `CONFIG_LWIP_DHCP_OPTIONS_LEN=128` exists because the name travels twice
  in the DHCP request.
- MQTT inbound buffer is raised to 4096 for the ~1.2 KB config push. `mqttwrapper`
  cannot unregister a handler, so a config push ends in a restart.
- Plain-HTTP OTA needs `CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP=y`; v6.0.3 defaults it off
  (v6.0.1 defaulted it on, which hid the problem on the Mac).
- `PROJECT_VER` is passed on every build — leave it, it is what makes "did the
  push land" answerable instead of reporting the version of the first configure.
- `invert_color(true)` belongs to the ST7789 only. The CYD was once declared an
  ST7789 and came out as a colour negative.
- Backlight is LEDC timer 0 / channel 0; the status LED timer 2. If the camera is
  ever re-enabled its XCLK must take timer 1, because the camera driver's
  default silently reprograms the backlight.
- Before the first state arrives a toggle press sends OFF, so the first press on a
  lamp that is already off looks like nothing happened.
- Every mianesp dependency tracks `version: main`, so upstream moves under the
  build. It has broken this tree before (the `webserver` split).

## House integration

- Broker `mqtt2.mianos.com` (LAN only).
- Zigbee through `zigbridge` (`ZbSend`, state in `tele/zigbridge/SENSOR`).
- Aircon through the Tasmota IR bridge `irbed`; the panel publishes a bare
  `ON`/`OFF` to `nodered/aircon` and Node-RED owns the IRHVAC frame.
- Office light: `nodered/office-light-control.json` keeps the room lit on presence
  while it is dark, with a 30-minute ON hold when someone presses the panel. An
  OFF press is not a hold; if the room is occupied and dark the next decision
  turns it back on. The panel only publishes `cmnd/officelight/POWER`.
- Shared LDR: `ldr3` publishes `tele/ldr/lux` (APDS9960) every 60 s; every panel
  subscribes to it for brightness.

## Open work

- `sunton` compiles and has never run; its touch ranges are placeholders.
- The lux-to-brightness curve is a log mapping in `main.cpp` from the per-panel
  Minimum floor (default 30) to 80%, over 0 to 100,000 lux; the floor is now
  adjustable on the glass.
- Ideas the user has raised: the shared lux reading on screen, the QMI8658 IMU to
  wake on pick-up and sleep face-down, battery level from the ADC divider.

## Verify before claiming it works

Build warning-free; the boot log's controller line (`ILI9341 320x240 up, touch ok`
on the CYD); a tap that logs `tap '<label>'` for the button it visibly landed on;
a `stat/<name>/bright` source changing to `ldr` after a `tele/ldr/lux` message;
and an OTA that rolls back when the image is deliberately broken.
