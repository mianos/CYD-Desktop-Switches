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

**Builds happen on esp-builder** (`esp-builder.mianos.com`), which has ESP-IDF
v6.0.3. The Mac still works for a quick compile — `build.sh` picks the checkout
and serial port per platform — but its IDF is v6.0.1, so the two produce
different binaries from different `sdkconfig`s. Deploy from esp-builder.

```bash
# on esp-builder
cd ~/walocal/bedroompanel && git pull && ./build.sh
cp build/bedroom_panel.bin ~/firmware/bedroom_panel-$(date +%Y%m%d-%H%M%S).bin
```

That directory is served by `~/firmware/serve.sh` (python http.server on 8000,
restarted from cron at boot), so the image is reachable at
`http://esp-builder.mianos.com:8000/<file>`; on the LAN the address is
`131.84.1.42`.

Then tell the panel to fetch it:

```bash
mosquitto_pub -h mqtt2.mianos.com -t cmnd/bedroom/ota \
  -m '{"url":"http://131.84.1.42:8000/bedroom_panel-<stamp>.bin"}'
```

Progress arrives on `stat/bedroom/OTA`, then the panel reboots into the new slot
and the rollback check applies. Two caveats: the static server is
single-threaded and managed ~25 KB/s in testing, so a deploy takes a minute or
two; and the panel must be on the LAN — `mqtt2.mianos.com` and the firmware
server are both local-only.

Pushing instead of pulling also still works, from either host:

```bash
./build.sh ota bedroom.mianos.com     # POST /firmware
```

Initial USB flashing needs the panel on the desk, `./build.sh monitor`, and the
Type-C cable.

## Health

`GET /healthz` reports Wi-Fi/MQTT state, the broker in use, the config topic and
the full publish surface (`buttons`). A panel whose buttons do nothing is nearly
always pointed at the wrong broker or still running placeholders, and both show
up there in one request.

## Touch calibration

Calibrated on the unit in hand: the CST816D's axes are transposed against the
panel, so `main/Ui.cpp` maps raw Y onto screen X and reversed raw X onto screen
Y, with the measured edge values as its ranges. Each press logs its raw pair, so
recalibration is four corner presses and four numbers.
