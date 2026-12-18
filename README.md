# bedroompanel — bedside control panel

ESP-IDF firmware for a wall of touch panels: two reading lamps, the blinds, the
aircon and the fan, on a touchscreen whose backlight follows the shared LDR device on MQTT.

Ported from an earlier office project (`cyd-display-test`, a "Cheap Yellow
Display"), and it keeps that project's central design point: **the firmware knows
nothing about lights, blinds or aircon.** What the panel shows and what it
publishes comes from a JSON config, so the layout and the devices are data, not
code. Two panels in the same house run the same image with different configs.

## Boards

One codebase, four boards, one header each in `main/boards/`. `BOARD=` (see
[Build](#build)) picks the header, the target SoC, the build directory and the
sdkconfig; nothing else has to be said.

| `BOARD=` | Machine | Panel | Touch | Onboard light sensor (unused) | Flash |
|---|---|---|---|---|---|
| `cyd` (default) | CYD ESP32-2432S028R, ESP32-WROOM-32 | 2.8" 320x240 ILI9341 | XPT2046, resistive, own SPI bus | LDR on ADC1 | 4 MB |
| `freenove` | Freenove FNK0114N | 3.5" 320x480 ST7796 | XPT2046, resistive, shares the LCD bus | none | 4 MB |
| `sunton` | Sunton ESP32-3248S035C | 3.5" ST7796 | GT911, capacitive, I2C | LDR on ADC1 | 4 MB |
| `office` | Waveshare ESP32-S3-Touch-LCD-2, ESP32-S3R8 | 2" 240x320 ST7789 IPS | CST816D, capacitive, I2C | OV2640 on the DVP header | 16 MB |

Brightness no longer uses any of those sensors: every panel follows the shared
APDS9960 (`ldr3`) published at `tele/ldr/lux`.

The `sunton` header comes from Sunton's board support package and compiles, but
has never run on glass; the other three are in service. Every board also has an
RGB status LED except the Waveshare, which has none.

Pins, geometry, orientation and factory touch ranges come from each board's own
source rather than guesswork, and each header names the controls that are *not*
the CYD's — the Freenove's backlight is on GPIO 27 and its touch controller hangs
off the display's SPI bus; the CYD's touch has a bus to itself.

Why more than one board: the S3 module carries a ceramic chip antenna with no
keep-out and measures about −80 dBm on a bedside table, which costs about a
second on every press. The bedroom is where that matters, so the panels there use
the WROOM's PCB antenna and give up the camera, the PSRAM and the screen size.
All of them keep dual OTA and rollback — 3.75 MiB slots in 16 MB, 1.875 MiB in
4 MB.

## Build

Needs ESP-IDF v6.0.x (developed against v6.0.3). Nothing else: `idf.py` fetches
the managed components on the first configure. `build.sh` sources `export.sh`
itself, so `IDF_PATH` only has to point at a checkout.

```bash
git clone git@github.com:mianos/CYD-Desktop-Switches.git bedroompanel && cd bedroompanel
cp main/local_settings.example.h main/local_settings.h   # set the broker host
BOARD=cyd ./build.sh
```

`main/local_settings.h` is git-ignored and holds the broker; without it the image
builds and boots but never joins anything (it is guarded by `__has_include`, so
omitting the file is not a build error).

The sdkconfig is **generated**, not committed, from three fragments the tree
carries:

```
sdkconfig.defaults              rollback, C++ runtime, DHCP option budget, plain-HTTP OTA
sdkconfig.defaults.<target>     flash size, console, PSRAM, partition table
sdkconfig.board-<board>         the Kconfig board choice
```

Each board keeps its own `sdkconfig.<board>` and `build-<board>/`, so switching
between boards never costs another one its settings, and never costs a panel its
provisioning.

Options:

```bash
BOARD=cyd ./build.sh                 # build only
BOARD=cyd ./build.sh flash           # over USB, needs PORT= or a /dev/cu.* port
BOARD=cyd ./build.sh ota <host>      # push to a panel already on the LAN
./build.sh path                      # where the built .bin lands
NAME=tjbed BOARD=freenove ./build.sh # factory-default device name (NVS wins after)
```

`NAME` only matters on a panel that has never been named: it is the compiled-in
default for the base topic, the MQTT client id and the hostname, so a second
panel of the same board must not inherit the first one's.

### Deploy to a running panel

`deploy.sh` builds, copies the image into the LAN firmware server
(`~/firmware`, plain HTTP on port 8000) and tells the panel to pull it:

```bash
BOARD=cyd ./deploy.sh                      # bedroom panel
BOARD=freenove PANEL=tjbed ./deploy.sh     # the 3.5" panel
```

`BOARD` picks what to compile, `PANEL` picks which panel is told to update; the
name a panel answers to is the one in its NVS, not the board it was built for.
Progress prints from `stat/<name>/OTA` and the panel rolls back if the new image
never gets on the network.

Pushing is also available directly — `POST /firmware` with the `.bin` as the body
— which is what `./build.sh ota <host>` does. The server is single-threaded at
roughly 25 KB/s, so a deploy takes a minute or two. Pull OTA over a weak signal
tends to stall at 0 %, so pushing is the reliable direction.

### First flash

A blank board needs the cable once: `BOARD=cyd ./build.sh flash`. If the panel
has never been provisioned it asks on the console (115200) for the Wi-Fi SSID and
then the password, one per line; it stores them and joins. ESP-Touch v2
provisioning also works.

The broker, the port and the optional username come from `local_settings.h` (or
`cmnd/<name>/settings` later); the image itself carries no site details.

## What it does

- Rows of buttons from a JSON config: a label, a topic, a payload.
- Optionally a `state` topic, so a button shows the real device state and a
  toggle always sends the opposite of what the device is actually doing.
- Optional `query`, re-sent on connect and every `poll_s`, so state missed while
  offline repairs itself.
- The shared APDS9960 on MQTT (`tele/ldr/lux`) drives the backlight, mapped
  logarithmically from a per-panel Minimum floor (default 30) to 80%. A button
  named in the config's `keep_bright` list
  (the room's `LIGHT`) holds the backlight at `CONFIG_PANEL_BRIGHTNESS` while it
  is ON. There is no local light sensor or night rule.
- Daily clock, Wi-Fi/MQTT status and the IR bridge's last-seen on the status row.

## Config

`main/default_config.json` is embedded at build time and used until a config is
stored over MQTT. The committed copy carries placeholders — `0xAAAA` for a lamp —
so a fresh flash looks alive and does nothing.

| Row | Button | Publishes | State |
|-----|--------|-----------|-------|
| 1 | MY LAMP (toggle) | `cmnd/zigbridge/ZbSend` `{"Device":"0xAAAA","send":{"Power":"On"\|"Off"}}` | `tele/zigbridge/SENSOR` `ZbReceived.0xAAAA.Power` |
| 1 | TJ LAMP (toggle) | same, `0xBBBB` | same, `0xBBBB` |
| 2 | UP / STOP / DOWN | `cmnd/zigbridge/ZbSend` `{"Device":"0xCCCC","Write":{"EF00/0401":0\|1\|2}}` | — |
| 3 | AIRCON (toggle) | `cmnd/aircon/POWER` `ON` \| `OFF` | `stat/aircon/RESULT` `POWER` |
| 3 | FAN (toggle) | `cmnd/zigbridge/ZbSend`, `0xDDDD` | `tele/zigbridge/SENSOR` `0xDDDD.Power` |

Blind DP1 is the Tuya control enum: `0` open, `1` stop, `2` close.

Push a real one (kept out of git, see `*.local.json`):

```bash
mosquitto_pub -h <broker> -t cmnd/<name>/config -f bedroom-config.local.json
# back to the firmware default:
mosquitto_pub -h <broker> -t cmnd/<name>/config -m '{"reset":true}'
```

The panel answers on `stat/<name>/CONFIG`, restarts into the new config, and
rejects (keeping the old one) anything invalid. Full schema in `main/Config.h`.

The config may name buttons in `keep_bright` whose ON state stops the shared LDR
from dimming the panel:

```json
{"keep_bright": ["LIGHT"]}
```

The live bedroom and bed 2 configs use
`["Rob Lamp", "TJ LAMP", "LIGHT"]`; the office uses `["LIGHT"]` only. The desk
lamp (the office's `DESK` button) does not hold the backlight on.

## Night clock

The clock face is Bebas Neue (OFL, `tools/fonts/`) at 174 px, with Inter for
the small date; the generated 4bpp face is anti-aliased. The clock uses warm
amber (`#E0A96D`) on a near-black warm background to keep blue light low.

A panel can show a full-screen dim clock when it is idle at night. It is data, so
it is off unless a panel's config includes a `night_clock` object:

```json
"night_clock": {
  "enabled": true,
  "start": "22:00",
  "end": "07:00",
  "brightness": 5,
  "wake_timeout_s": 10,
  "idle_grace_s": 60
}
```

`brightness` is the clock backlight percentage (1-20); it is independent of the
LDR while the clock is showing. `idle_grace_s` is how long the menu must be idle
before the clock appears after the schedule starts. Any touch wakes the menu for
`wake_timeout_s` (3-120 s, default 10) and the first touch is consumed so it does
not press the button under the finger. The clock does not appear while a
`keep_bright` button is on or during touch calibration.

For a daytime test, force it without waiting for the schedule:

```bash
mosquitto_pub -h mqtt2.mianos.com -t cmnd/office/night -m '{"force":true}'
curl -s http://office.mianos.com/healthz | jq '{night_mode,night_clock,night_forced,night_brightness}'
# tap the glass: the menu appears, then returns to the clock after 10 s
mosquitto_pub -h mqtt2.mianos.com -t cmnd/office/night -m '{"force":false}'
```

`force` is runtime-only (not stored in NVS) and overrides the schedule; it is
acknowledged on `stat/<name>/NIGHT`. The `/healthz` fields `night_mode`,
`night_clock` and `night_forced` make the test observable.

## Settings

NVS, via `cmnd/<name>/settings`:

```json
{"sensor_name": "bedroom"}
```

The name is also the hostname and topic base and is capped at 32 characters.
`mqtt_server`, `mqtt_port`, `mqtt_user`, `mqtt_pass` and
`min_brightness` (1-80, default 30) are also accepted. The old brightness/night
keys (`auto_dim`, `bright_ceil`, `bright_floor`, `light_poll_s`, `night_from`,
`night_to`, `night_level`) are gone and ignored.

The LDR night floor can also be set over MQTT:

```bash
mosquitto_pub -t cmnd/bedroom/settings -m '{"min_brightness":30}'
```

## Brightness

All panels follow the shared APDS9960 device on MQTT (`tele/ldr/lux`), except
when a `keep_bright` button is ON, which holds the backlight at
`CONFIG_PANEL_BRIGHTNESS` (80%). The LDR `lux` field maps logarithmically from
the per-panel `min_brightness` floor (default 30) to the 80% ceiling:

```text
level = floor + (80 - floor) * clamp(log10(lux + 1) / 5, 0, 1)
```

So with the default floor, 0 lux is 30% and 100,000 lux is 80%. The floor keeps
the glass readable at night and is adjustable on each panel; the mapping and
range are fixed in
`main/main.cpp` (`levelForLux`). Before the first reading arrives the panel uses
`CONFIG_PANEL_BRIGHTNESS` (80%).

The chosen level and source (`ldr`, `keep_bright`, `forced` or `boot`) are
published to `stat/<name>/bright` on every change. There is no night window, no
local LDR or camera sampling, no `tele/<name>/light`, and no
`cmnd/<name>/night` or `cmnd/panels/night` topic any more. The override order is
forced level, `keep_bright`, LDR, boot default. The forced level is:

```bash
mosquitto_pub -t cmnd/bedroom/brightness -m '{"level": 4}'
mosquitto_pub -t cmnd/bedroom/brightness -m '{"level": -1}'
```

`-1` hands the glass back to `tele/ldr/lux`.

## Health

`GET /healthz` reports Wi-Fi/MQTT state, the broker in use, the config topic and
the full publish surface (`buttons`). A panel whose buttons do nothing is nearly
always pointed at the wrong broker or still running placeholders, and both show
up there in one request. `GET /firmware` reports the running version (the git
describe of the build), its build time and which OTA slot it came from.

## Touch calibration

Calibration is reached from the settings page: gear, then CALIBRATE TOUCH, then
four presses. It returns to the panel by itself when the fourth lands, so there
is no exit button to find, and a failed fit says so and offers another go.
BOOT (GPIO 0) starts the same thing directly, which is the way in if the touch is
far enough out that the status bar cannot be hit. A press only counts when it lands
near the target, so brushing the page does not consume a corner.

## Settings page

Tapping anywhere in the status bar to the left of the MQTT/WIFI indicators
opens it (the gear is a marker, not a small hit target), and holding the status
bar does too. It holds the **brightness slider**, **AUTO (LDR)**, **CALIBRATE TOUCH** and
**BACK**, plus a **Min brightness** slider. Dragging Brightness forces that level
over MQTT; Min brightness sets the LDR floor and is saved in NVS. AUTO hands the
backlight back to the LDR / `keep_bright` rules. A hold anywhere returns. NIGHT
is gone.

Two layers. Each header carries the measured raw ranges for that glass
(`kTouchRawXMin` … in `main/boards/*.h`), which is what a board runs on when it
has never been calibrated. On top of that, the panel can fit its own four-point
affine and keep it in NVS:

- hold **BOOT** (GPIO 0) until the calibration page appears;
- press the four targets in turn;
- BOOT again returns to the UI, and `touchcal` in NVS now wins over the header.

Calibration is per panel, not per board, so it survives reflashing (NVS lives
outside the OTA slots) and does not travel to the next unit. `BOOT` also aborts:
a press there leaves calibration without saving.

`GET /healthz` says which map is in force — `"touch_cal": "fitted"` with `cal_a`
… `cal_f`, or `"board"` when the header's ranges are still doing the work. The
fitted map exists nowhere else, so those six numbers are the only record of it
outside NVS: worth keeping before a chip erase.
