#!/usr/bin/env bash
# Build, publish and deploy in one step. Meant to be run on esp-builder:
#
#     ./deploy.sh
#
# The image goes to ~/firmware (served on 8000) and the panel is told to pull
# it. Builds take a couple of minutes; progress is printed as it comes.
set -euo pipefail
cd "$(dirname "$0")"

./build.sh

STAMP=$(date +%Y%m%d-%H%M%S)
DEST="$HOME/firmware/bedroom_panel-$STAMP.bin"
cp build/bedroom_panel.bin "$DEST"
# The panel fetches over the LAN, so give it the LAN address rather than the
# public name the builder is also reachable by.
URL="http://131.84.1.42:8000/$(basename "$DEST")"
echo "published $DEST"
echo "deploying $URL"

tools/publish_ota.py "$URL"
echo "panel accepted the image; it will reboot into it."
