#!/usr/bin/env bash
# Build wrapper: ./build.sh [flash|monitor|ota <host>]. Sets the target on first run.
#
# Builds on the Mac and on esp-builder. The two hosts have different IDF checkouts
# and different serial ports, so both are resolved per platform rather than
# hardcoded — esp-builder is where this belongs now, and it has neither
# /Users/robertfowler paths nor /dev/cu.* devices.
#
# TARGET selects the board (the Kconfig board choice follows the target, see
# main/Kconfig.projbuild). It defaults to esp32s3, the office panel. The bedroom
# panel is:
#
#     TARGET=esp32 ./build.sh
#
# The two keep separate build directories and separate sdkconfig files, so
# switching between them does not throw away the other's configuration — and in
# particular does not cost the bedroom panel its provisioning.
set -e
set -o pipefail

# Builds belong on esp-builder. The Mac still works (it has an IDF checkout) but
# it is a different version and its fans make it unpopular; see AGENTS.md.
case "$(uname -s)" in
    Darwin) IDF_PATH=${IDF_PATH:-$HOME/.espressif/v6.0.1/esp-idf}
            echo "note: building on the Mac; esp-builder is the build host" >&2 ;;
    *)      IDF_PATH=${IDF_PATH:-$HOME/esp-idf} ;;
esac
export IDF_PATH
# shellcheck disable=SC1091
. "$IDF_PATH/export.sh" >/dev/null 2>&1
cd "$(dirname "$0")"

TARGET=${TARGET:-esp32s3}
case "$TARGET" in
    esp32s3) BUILD_DIR=build;      SDKCONFIG=sdkconfig ;;
    esp32)   BUILD_DIR=build-esp32; SDKCONFIG=sdkconfig.esp32 ;;
    *) echo "unsupported TARGET=$TARGET (esp32s3 or esp32)" >&2; exit 1 ;;
esac
# cmake fills in the app description (version/date shown by /firmware) from
# PROJECT_VER at *configure* time, so an incremental build kept reporting the
# version of whatever commit first configured the directory. Passing it on every
# invocation changes the cache value whenever the commit does, which forces the
# reconfigure that refreshes it.
PROJECT_VER=$(git describe --always --dirty 2>/dev/null || echo dev)
IDF_ARGS=(-B "$BUILD_DIR" -D "SDKCONFIG=$SDKCONFIG" -D "PROJECT_VER=$PROJECT_VER")

if [ -z "${PORT:-}" ]; then
    PORT=$(ls /dev/cu.usbmodem* /dev/ttyACM* /dev/ttyUSB* 2>/dev/null | head -1 || true)
fi

if [ ! -f "$SDKCONFIG" ] || ! grep -q "CONFIG_IDF_TARGET=\"$TARGET\"" "$SDKCONFIG" 2>/dev/null; then
    idf.py "${IDF_ARGS[@]}" set-target "$TARGET"
fi
idf.py "${IDF_ARGS[@]}" build 2>&1 | tee /tmp/bedroom_build.log | tail -n 40

case "$1" in
    flash)
        [ -n "$PORT" ] || { echo "no serial port found; set PORT=" >&2; exit 1; }
        idf.py "${IDF_ARGS[@]}" -p "$PORT" flash
        ;;
    monitor)
        [ -n "$PORT" ] || { echo "no serial port found; set PORT=" >&2; exit 1; }
        idf.py "${IDF_ARGS[@]}" -p "$PORT" flash monitor
        ;;
    ota)
        # Push the freshly built image to a running panel over the LAN:
        #   ./build.sh ota bedroom.mianos.com      (or OTA_HOST=bedroom ./build.sh ota)
        # The device streams it into the inactive OTA slot, reboots into it and
        # marks it valid once Wi-Fi comes back (otherwise it rolls back).
        # The pull path is the other way round — publish the image and send
        # cmnd/bedroom/ota {"url": ...}; see README.md.
        HOST=${OTA_HOST:-${2:-}}
        if [ -z "$HOST" ]; then
            echo "usage: ./build.sh ota <ip-or-host>   (or set OTA_HOST)" >&2
            exit 1
        fi
        # 'Expect:' off: esp_http_server never sends 100-continue, so curl would
        # otherwise stall for a second before uploading the body.
        curl -fsS -H 'Expect:' --data-binary "@$BUILD_DIR/bedroom_panel.bin" "http://$HOST/firmware"
        echo
        ;;
esac
