# bedroompanel — bedside control panel

ESP-IDF firmware for two touch panels: one beside the bed, and the office panel
the project grew out of. Two reading lamps, the blinds, the aircon and the fan, on
a touchscreen that also dims itself against the room light.

Ported from the office panel (`cyd-display-test`, a "Cheap Yellow Display"), and
it keeps that project's central design point: **the firmware knows nothing about
lights, blinds or aircon.** What the panel shows and what it publishes comes from
a JSON config, so the layout and the devices are data, not code.

## Hardware

Two boards, one codebase. The Kconfig board choice follows the target SoC, so
`TARGET` is all that ever has to be said; pins, geometry, orientation and
capability flags live in `main/boards/`, one header per board.

| Part | Office (`esp32s3`) | Bedroom (`esp32`) |
|---|---|---|
| Board | Waveshare ESP32-S3-Touch-LCD-2 (SKU 29667), ESP32-S3R8, 8 MB PSRAM, 16 MB flash | CYD ESP32-2432S028R, ESP32-WROOM-32, 4 MB flash (a 3.5" 3248S035C also has a header) |
| Panel | 2" 240x320 ST7789 IPS | 2.8" 320x240 ILI9341, BGR |
| Touch | CST816D, I2C0 48/47 | XPT2046 (resistive) on its own SPI3 bus, 25/32/39 |
| Light | OV2640/OV5640 on the DVP header, **as a meter only** | LDR on ADC1 channel 6 |
| Status LED | none | RGB on 4/16/17 |

Pin maps come from each board's own source — Waveshare's ESP-IDF demo, and the
Sunton board support package — rather than guesswork. Each board also carries its
own measured touch ranges, so calibration travels with the glass.

Why the split: the S3 module carries a ceramic chip antenna with no keep-out and
measures about −80 dBm on a bedside table, which costs about a second on every
press. The bedroom is the room where that matters, so it gets the WROOM's PCB
antenna; the office keeps the camera, the PSRAM and the 16 MB. Both retain
dual-OTA and rollback — 3.75 MiB slots in 16 MB, 1.875 MiB in 4 MB.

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

Builds run on **esp-builder**, not the Mac — one command, from anywhere:

```bash
ssh esp-builder 'cd ~/walocal/bedroompanel && ./deploy.sh'
```

That builds the office image, publishes the image to `~/firmware` and tells the panel to pull it
(`cmnd/bedroom/ota`), following progress on `stat/bedroom/OTA`. Initial USB
flashing needs the panel on the desk with the Type-C cable; `./build.sh monitor`
still works there if a serial port is present.

The bedroom panel is the `esp32` target and keeps its own build directory and
`sdkconfig.esp32`, so switching targets does not cost it its provisioning:

```bash
TARGET=esp32 ./build.sh
TARGET=esp32 ./build.sh ota bedroom.mianos.com
```

Pushing is also available as an escape hatch: `./build.sh ota bedroom.mianos.com`.

Notes: the image server is plain HTTP on the LAN, which needs
`CONFIG_ESP_HTTPS_OTA_ALLOW_HTTP` (already in `sdkconfig.defaults`). It is
single-threaded at roughly 25 KB/s, so a deploy takes a minute or two. The
broker and the server are both LAN-only.

## Health

`GET /healthz` reports Wi-Fi/MQTT state, the broker in use, the config topic and
the full publish surface (`buttons`). A panel whose buttons do nothing is nearly
always pointed at the wrong broker or still running placeholders, and both show
up there in one request.

## Touch calibration

Per board, stored in its header (`kTouchRaw*`) and applied by `main/Ui.cpp`, which
maps raw Y onto screen X and reversed raw X onto screen Y. Each press logs its raw
pair, so recalibration is four corner presses and four numbers.

The office panel is calibrated: the CST816D's axes are transposed against the
panel and its measured edges are recorded. The bedroom board's numbers are
placeholders until its unit is calibrated — a press lands roughly right, not
exactly.
