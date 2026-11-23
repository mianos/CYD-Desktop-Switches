#!/usr/bin/env bash
# Build, publish and deploy in one step. Meant to be run on esp-builder:
#
#     ./deploy.sh
#
# TARGET picks the board and PANEL picks which panel is told to update. They are
# separate because they diverge during a move: the S3 panel currently holds the
# bedroom identity, so the defaults stay bedroom/esp32s3 until it is
# re-provisioned as the office panel, after which it is
#
#     TARGET=esp32 PANEL=bedroom ./deploy.sh      # bedroom CYD
#     TARGET=esp32s3 PANEL=office ./deploy.sh     # office S3 board
#
# TARGET picks the board and PANEL picks which panel is told to update. They are
# separate because they diverge during a move: the S3 panel currently holds the
# bedroom identity, so the defaults stay bedroom/esp32s3 until it is
# re-provisioned as the office panel, after which it is
#
#     TARGET=esp32 PANEL=bedroom ./deploy.sh      # bedroom CYD
#     TARGET=esp32s3 PANEL=office ./deploy.sh     # office S3 board
#
# The image goes to ~/firmware (served on 8000) and the panel is told to pull
# it. Builds take a couple of minutes; progress is printed as it comes.
set -euo pipefail
cd "$(dirname "$0")"

TARGET=${TARGET:-esp32s3}
PANEL=${PANEL:-bedroom}
case "$TARGET" in
    esp32s3) BUILD_DIR=build ;;
    esp32)   BUILD_DIR=build-esp32 ;;
    *) echo "unsupported TARGET=$TARGET" >&2; exit 1 ;;
esac

TARGET=${TARGET:-esp32s3}
PANEL=${PANEL:-bedroom}
case "$TARGET" in
    esp32s3) BUILD_DIR=build ;;
    esp32)   BUILD_DIR=build-esp32 ;;
    *) echo "unsupported TARGET=$TARGET" >&2; exit 1 ;;
esac

./build.sh

STAMP=$(date +%Y%m%d-%H%M%S)
DEST="$HOME/firmware/${PANEL}_panel-$STAMP.bin"
cp "$BUILD_DIR/bedroom_panel.bin" "$DEST"
# The panel fetches over the LAN, so give it the LAN address rather than the
# public name the builder is also reachable by.
URL="http://131.84.1.42:8000/$(basename "$DEST")"
echo "published $DEST"
echo "deploying $URL"

tools/publish_ota.py "$URL" "$PANEL" "$PANEL"
echo "panel accepted the image; it will reboot into it."
