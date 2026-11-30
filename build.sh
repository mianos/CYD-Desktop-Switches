#!/usr/bin/env bash
# Build one board's image, and optionally flash it or push it to a running panel.
#
#   BOARD=cyd ./build.sh                 # build (the bedroom panel; the default)
#   BOARD=cyd ./build.sh flash           # over USB, on the machine with the cable
#   BOARD=cyd ./build.sh ota <host>      # push over the LAN to a running panel
#   BOARD=freenove ./build.sh            # the 3.5" panel
#   ./build.sh path                      # print where the built .bin lands
#
# BOARD is cyd, freenove, sunton or office — the table in README.md says which
# machine each one is. Every board gets its own target, build directory and
# sdkconfig, so building one never costs another its settings, and never costs a
# panel its provisioning.
#
# The sdkconfig is generated on first use from three fragments the repository
# carries, rather than being a file somebody built once and forgot to commit:
#
#     sdkconfig.defaults              common: rollback, DHCP budget, plain-HTTP OTA
#     sdkconfig.defaults.<target>     flash size, console, PSRAM, partition table
#     sdkconfig.board-<board>         the Kconfig board choice
#
# so BOARD is the only thing that has to be said, and "which panel is this image
# for" is answered by the tree rather than by a menuconfig session.
set -e
set -o pipefail

# BOARD (and the older TARGET spelling) is resolved before IDF is touched, so
# `./build.sh path` and the usage errors work without a toolchain on the box.
if [ -z "${BOARD:-}" ] && [ -n "${TARGET:-}" ]; then
    case "$TARGET" in
        esp32)   BOARD=cyd ;;
        esp32s3) BOARD=office ;;
        *) echo "unsupported TARGET=$TARGET; use BOARD=cyd|freenove|sunton|office" >&2; exit 1 ;;
    esac
    echo "note: TARGET is now BOARD; building BOARD=$BOARD" >&2
fi
BOARD=${BOARD:-cyd}

# NAME is the device name compiled in as the factory default; the stored NVS
# value wins after the panel has been named once (cmnd/<name>/settings). It is a
# default because the second panel of a type must not join under the first one's
# name.
case "$BOARD" in
    cyd)      TARGET=esp32;   BUILD_DIR=build-cyd;      SDKCONFIG=sdkconfig.cyd;      NAME=${NAME:-bedroom} ;;
    freenove) TARGET=esp32;   BUILD_DIR=build-freenove; SDKCONFIG=sdkconfig.freenove; NAME=${NAME:-tjbed}   ;;
    sunton)   TARGET=esp32;   BUILD_DIR=build-sunton;   SDKCONFIG=sdkconfig.sunton;   NAME=${NAME:-sunton}  ;;
    office)   TARGET=esp32s3; BUILD_DIR=build-office;   SDKCONFIG=sdkconfig.office;   NAME=${NAME:-office}  ;;
    *) echo "unsupported BOARD=$BOARD (cyd, freenove, sunton, office)" >&2; exit 1 ;;
esac
BIN=$BUILD_DIR/bedroom_panel.bin

if [ "${1:-}" = path ]; then
    echo "$BIN"
    exit 0
fi

# Builds belong on a Linux builder; the Mac works but is a different IDF version
# and its fans make it unpopular. Both paths are resolved per platform rather
# than hardcoded.
case "$(uname -s)" in
    Darwin) IDF_PATH=${IDF_PATH:-$HOME/.espressif/v6.0.1/esp-idf}
            echo "note: building on the Mac; the Linux builder is the usual host" >&2 ;;
    *)      IDF_PATH=${IDF_PATH:-$HOME/esp-idf} ;;
esac
export IDF_PATH
# shellcheck disable=SC1091
. "$IDF_PATH/export.sh" >/dev/null 2>&1
cd "$(dirname "$0")"

# cmake fills in the app description (version and date, which /firmware reports)
# from PROJECT_VER at *configure* time, so an incremental build kept reporting
# the version of whatever commit first configured the directory. Passing it on
# every invocation changes the cached value whenever the commit does, which
# forces exactly the reconfigure that refreshes it.
PROJECT_VER=$(git describe --always --dirty 2>/dev/null || echo dev)
DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.$TARGET;sdkconfig.board-$BOARD"
IDF_ARGS=(-B "$BUILD_DIR" -D "SDKCONFIG=$SDKCONFIG" -D "SDKCONFIG_DEFAULTS=$DEFAULTS"
          -D "PROJECT_VER=$PROJECT_VER" -D "PANEL_SENSOR_NAME=$NAME")

if [ -z "${PORT:-}" ]; then
    PORT=$(ls /dev/cu.usbmodem* /dev/ttyACM* /dev/ttyUSB* 2>/dev/null | head -1 || true)
fi

# First build of a board, or a sdkconfig left behind from the other target:
# regenerate it from the fragments above.
if [ ! -f "$SDKCONFIG" ] || ! grep -q "CONFIG_IDF_TARGET=\"$TARGET\"" "$SDKCONFIG" 2>/dev/null; then
    echo "generating $SDKCONFIG for $BOARD ($TARGET) from $DEFAULTS" >&2
    idf.py "${IDF_ARGS[@]}" set-target "$TARGET"
fi
idf.py "${IDF_ARGS[@]}" build 2>&1 | tee "/tmp/panel_build_$BOARD.log" | tail -n 40

case "${1:-}" in
    "")
        ;;
    flash)
        [ -n "$PORT" ] || { echo "no serial port found; set PORT=" >&2; exit 1; }
        idf.py "${IDF_ARGS[@]}" -p "$PORT" flash
        ;;
    monitor)
        [ -n "$PORT" ] || { echo "no serial port found; set PORT=" >&2; exit 1; }
        idf.py "${IDF_ARGS[@]}" -p "$PORT" flash monitor
        ;;
    ota)
        # Push the freshly built image to a panel that is already running:
        #   BOARD=cyd ./build.sh ota bedroom.mianos.com   (or OTA_HOST=bedroom ...)
        # The device streams it into the inactive OTA slot, reboots into it and
        # marks it valid once Wi-Fi comes back; an image that never gets that far
        # rolls back on the next reset.
        HOST=${OTA_HOST:-${2:-}}
        if [ -z "$HOST" ]; then
            echo "usage: ./build.sh ota <ip-or-host>   (or set OTA_HOST)" >&2
            exit 1
        fi
        # 'Expect:' off: esp_http_server never sends 100-continue, so curl would
        # otherwise stall for a second before uploading the body.
        curl -fsS -H 'Expect:' --data-binary "@$BIN" "http://$HOST/firmware"
        echo
        ;;
    *)
        echo "usage: BOARD=cyd|freenove|sunton|office ./build.sh [flash|monitor|ota <host>|path]" >&2
        exit 1
        ;;
esac
