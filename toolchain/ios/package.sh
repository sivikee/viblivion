#!/bin/sh
# Packs the unsigned app as an .ipa (Payload/Oblivion.app), with the licences of what it carries. Installing signs it
# with the player's own Apple ID: toolchain/ios/install-device.sh on a Mac, or a sideloading tool.
#   toolchain/ios/package.sh [build/ios/Oblivion.app] [out.ipa]
set -e
APP="${1:-build/ios/Oblivion.app}"
OUT="${2:-build/ios/Oblivion.ipa}"
[ -d "$APP" ] || { echo "package.sh: no $APP" >&2; exit 1; }
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT INT TERM
mkdir "$W/Payload"
cp -R "$APP" "$W/Payload/Oblivion.app"
rm -rf "$W/Payload/Oblivion.app/_CodeSignature" "$W/Payload/Oblivion.app/embedded.mobileprovision"
OUT_ABS=$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")
rm -f "$OUT_ABS"
(cd "$W" && zip -qry "$OUT_ABS" Payload)
echo "$OUT_ABS"
