# bedroompanel — bedside control panel

ESP-IDF firmware for a **Waveshare ESP32-S3-Touch-LCD-2** beside the bed: two
reading lamps, the blinds, the aircon and the fan, on a touchscreen that also
dims itself against the room light.

Ported from the office panel (`cyd-display-test`, a "Cheap Yellow Display"), and
it keeps that project's central design point: **the firmware knows nothing about
lights, blinds or aircon.** What the panel shows and what it publishes comes from
a JSON config, so the layout and the devices are data, not code.

## Hardware

| Part | Detail |
|---|---|
| Board | Waveshare ESP32-S3-Touch-LCD-2 (SKU 29667), ESP32-S3R8, 8 MB PSRAM, 16 MB flash |
| Panel | 2" 240x320 ST7789 IPS, landscape, LEDC backlight on GPIO 1 |
| Touch | CST816D capacitive, I2C0 48/47 |
| Camera | OV2640/OV5640 header, used **only as an ambient-light meter** |
| IMU | QMI8658 on I2C0 (present, not used yet — see AGENTS.md) |

Pin map, orientation and the camera's DVP pins are all in `main/Board.h`, taken
from Waveshare's own ESP-IDF demo rather than guessed.

There is no RGB status LED on this board (the CYD had one), so `display::setLed()`
is a no-op and Wi-Fi/MQTT state shows in the status bar only.

## What it does

- Rows of buttons from a JSON config: a label, a topic, a payload.
- Optionally, a `state` topic makes a button show the real device state, so a
  toggle always sends the opposite of what the device is actually doing.
- Optional `query`, re-sent on connect and every `poll_s`, so a state missed
  while offline repairs itself.
- The camera measures room light every `light_poll_s` and drives the backlight
  between `bright_floor` and `bright_ceil`; the reading is published to
  `tele/<name>/light` for automation.
- Wi-Fi is ESP-Touch v2 provisioning (mianesp `wifimanager`); OTA is push
  (`POST /firmware`) or pull (`cmnd/<name>/ota`).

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

Push the real one (kept in `bedroom-config.local.json`, git-ignored):

```bash
mosquitto_pub -h mqtt2.mianos.com -t cmnd/bedroom/config -f bedroom-config.local.json
# back to the firmware default:
mosquitto_pub -h mqtt2.mianos.com -t cmnd/bedroom/config -m '{"reset":true}'
```

The panel answers on `stat/bedroom/CONFIG`, restarts into the new config, and
rejects (keeping the old one) anything invalid. Full schema in `main/Config.h`.

## Settings

NVS, via `cmnd/bedroom/settings`:

```json
{"sensor_name": "bedroom", "auto_dim": 1, "bright_ceil": 80,
 "bright_floor": 12, "light_poll_s": 30}
```

`auto_dim: 0` pins the glass at `bright_ceil`. The name is also the hostname and
topic base and is capped at 32 characters.

The broker is not compiled in — it comes from `main/local_settings.h`
(git-ignored), which is why a fresh clone cannot join until it has one.

## Build, flash, deploy

```bash
./build.sh                 # build for esp32s3
./build.sh monitor         # first flash over USB-C (native USB-Serial-JTAG)
./build.sh ota <host>      # push to a live panel: POST /firmware
```

OTA pull, which is how **esp-builder** deploys, is the other way round — the
image is published and the panel is told where it is:

```bash
ssh esp-builder 'cd fw && cp bedroom_panel.bin bedroom_panel-$(date +%s).bin'
mosquitto_pub -h mqtt2.mianos.com -t cmnd/bedroom/ota \
  -m '{"url":"http://esp-builder.mianos.com/fw/bedroom_panel-<stamp>.bin"}'
```

Progress arrives on `stat/bedroom/OTA`. Either path boots PENDING_VERIFY and is
rolled back automatically if the panel does not get back on the network within
two minutes — see `otaVerifyTask()` in `main/main.cpp`.

## Health

`GET /healthz` reports Wi-Fi/MQTT state, the broker in use, the config topic and
the full publish surface (`buttons`). A panel whose buttons do nothing is nearly
always pointed at the wrong broker or still running placeholders, and both show
up there in one request.

## Touch calibration

The CST816D reports in the glass's own axes and the driver does no scaling. The
mapping in `main/Ui.cpp` assumes the controller reads roughly 0-319 along the
long axis and 0-239 along the short one, and each press logs its raw pair. If
taps land short, transposed or mirrored, correct `kRawLong*`/`kRawShort*` there,
or `board::kTouchSwapXY`/`kTouchMirror*` in `main/Board.h`.
