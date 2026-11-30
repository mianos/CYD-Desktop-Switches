#!/usr/bin/env bash
# Build a board's image, publish it to the LAN firmware server, and tell a
# running panel to pull it.
#
#     BOARD=cyd      ./deploy.sh                     # bedroom panel
#     BOARD=freenove PANEL=tjbed ./deploy.sh         # the 3.5" panel
#
# BOARD picks what to compile; PANEL picks which panel is told to update. They
# are separate on purpose: the image is fetched by name over MQTT, and the name
# the panel keeps in NVS is what counts, not the board it happened to be built
# for. Recovering a panel flashed with the wrong identity is therefore
# `PANEL=<its real name> ./deploy.sh`.
#
# The image is copied into the server's directory (~/firmware, plain HTTP on
# port 8000) and the panel fetches it over the LAN at roughly 25 KB/s, so give it
# a minute or two. Progress is printed as it arrives.
set -euo pipefail
cd "$(dirname "$0")"

export BOARD=${BOARD:-cyd}
case "$BOARD" in
    cyd)      DEFAULT_PANEL=bedroom ;;
    freenove) DEFAULT_PANEL=tjbed ;;
    sunton)   DEFAULT_PANEL=sunton ;;
    office)   DEFAULT_PANEL=office ;;
    *) echo "unsupported BOARD=$BOARD (cyd, freenove, sunton, office)" >&2; exit 1 ;;
esac
PANEL=${PANEL:-$DEFAULT_PANEL}

SERVER=${SERVER:-}
if [ -z "$SERVER" ]; then
    # The panel fetches over the LAN, so advertise the builder's LAN address
    # rather than a public name that may not resolve from the panel's VLAN.
    HOST_IP=$(hostname -I 2>/dev/null | awk '{print $1}')
    SERVER="http://${HOST_IP:-127.0.0.1}:8000"
fi
STORE=${FIRMWARE_DIR:-$HOME/firmware}

BIN=$(./build.sh path)
./build.sh

mkdir -p "$STORE"
STAMP=$(date +%Y%m%d-%H%M%S)
DEST="$STORE/${PANEL}_panel-$STAMP.bin"
cp "$BIN" "$DEST"
URL="$SERVER/$(basename "$DEST")"
echo "published $DEST"
echo "deploying $URL to $PANEL"

tools/publish_ota.py "$URL" "$PANEL"
echo "panel accepted the image; it will reboot into it."
