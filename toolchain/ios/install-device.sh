#!/bin/sh
# Signs the app with your own development identity and a provisioning profile that covers the device, installs it
# on the iPhone or iPad connected over USB, and optionally copies the game into it.
#   toolchain/ios/install-device.sh [--app build/ios/Oblivion.app] [--device UDID] [--identity SHA1]
#                                   [--profile file.mobileprovision] [--game OBLIVION_FOLDER] [--launch]
# Defaults: the first paired device, the only codesigning identity, and a profile (Xcode's, ~/Library/Developer/
# Xcode/UserData/Provisioning Profiles) whose app ID covers the bundle ID and that lists the device and the identity.
# --game copies Data, Oblivion_default.ini and the GOG install's Local/Oblivion/Plugins.txt into the app's Documents.
set -e

APP=build/ios/Oblivion.app DEVICE= IDENTITY= PROFILE= GAME= LAUNCH=
while [ $# -gt 0 ]; do
    case $1 in
    --app) APP=$2; shift ;;
    --device) DEVICE=$2; shift ;;
    --identity) IDENTITY=$2; shift ;;
    --profile) PROFILE=$2; shift ;;
    --game) GAME=$2; shift ;;
    --launch) LAUNCH=1 ;;
    *) echo "install-device.sh: unknown option $1" >&2; exit 2 ;;
    esac
    shift
done
[ -d "$APP" ] || { echo "install-device.sh: no $APP (build it first)" >&2; exit 1; }
W=$(mktemp -d)
trap 'rm -rf "$W"' EXIT INT TERM

if [ -z "$DEVICE" ]; then
    xcrun devicectl list devices --json-output "$W/devices.json" >/dev/null
    DEVICE=$(python3 -I -c '
import json, sys
for d in json.load(open(sys.argv[1]))["result"]["devices"]:
    p = d.get("hardwareProperties", {})
    if p.get("reality") == "physical" and d.get("connectionProperties", {}).get("pairingState") == "paired" \
            and d.get("connectionProperties", {}).get("tunnelState") != "unavailable":
        print(p["udid"]); break' "$W/devices.json")
    [ -n "$DEVICE" ] || { echo "install-device.sh: no paired iPhone or iPad is connected" >&2; exit 1; }
fi
if [ -z "$IDENTITY" ]; then
    IDENTITY=$(security find-identity -v -p codesigning | awk '/[0-9]+\) [0-9A-F]{40}/ {print $2; exit}')
    [ -n "$IDENTITY" ] || { echo "install-device.sh: no code signing identity: sign in to Xcode with your Apple ID once" >&2; exit 1; }
fi
BUNDLE_ID=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$APP/Info.plist")

# The profile: given, or the newest one that covers the bundle ID, the device and the identity.
PROFILE=$(python3 -I - "$BUNDLE_ID" "$DEVICE" "$IDENTITY" "$PROFILE" <<'PY'
import datetime, glob, hashlib, os, plistlib, subprocess, sys
bundle, device, identity, given = sys.argv[1:]
paths = [given] if given else glob.glob(os.path.expanduser('~/Library/Developer/Xcode/UserData/Provisioning Profiles/*.mobileprovision')) + \
    glob.glob(os.path.expanduser('~/Library/MobileDevice/Provisioning Profiles/*.mobileprovision'))
best = None
for p in paths:
    d = plistlib.loads(subprocess.run(['security', 'cms', '-D', '-i', p], capture_output=True, check=True).stdout)
    app_id = d['Entitlements']['application-identifier'].split('.', 1)[1]
    if not (app_id == bundle or (app_id.endswith('*') and bundle.startswith(app_id[:-1]))):
        continue
    if device not in d.get('ProvisionedDevices', []) and not d.get('ProvisionsAllDevices'):
        continue
    if identity.upper() not in [hashlib.sha1(c).hexdigest().upper() for c in d['DeveloperCertificates']]:
        continue
    if d['ExpirationDate'] < datetime.datetime.now():
        continue
    if not best or d['ExpirationDate'] > best[1]['ExpirationDate']:
        best = (p, d)
if not best:
    sys.exit('install-device.sh: no provisioning profile covers %s on this device: in Xcode, make and run any app '
             'on the device once with your Apple ID (or pass --profile)' % bundle)
print(best[0])
PY
)
security cms -D -i "$PROFILE" > "$W/profile.plist"
TEAM=$(/usr/libexec/PlistBuddy -c 'Print :TeamIdentifier:0' "$W/profile.plist")
echo "Device $DEVICE, team $TEAM, profile $(basename "$PROFILE")"

# Sign: the framework, then the app with the profile's team and the app's own ID.
cp -R "$APP" "$W/Oblivion.app"
A="$W/Oblivion.app"
cp "$PROFILE" "$A/embedded.mobileprovision"
cat > "$W/entitlements.plist" <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>application-identifier</key><string>$TEAM.$BUNDLE_ID</string>
  <key>com.apple.developer.team-identifier</key><string>$TEAM</string>
  <key>get-task-allow</key><true/>
</dict></plist>
PL
codesign --force --sign "$IDENTITY" --timestamp=none "$A/Frameworks/MoltenVK.framework"
codesign --force --sign "$IDENTITY" --timestamp=none --entitlements "$W/entitlements.plist" "$A"
xcrun devicectl device install app --device "$DEVICE" "$A"

if [ -n "$GAME" ]; then
    # Into Documents, as on the desktop: Data, the default ini, the load order. Copied as files, so a second run
    # sends them again (devicectl has no "only if different").
    copy() {
        xcrun devicectl device copy to --device "$DEVICE" --domain-type appDataContainer \
            --domain-identifier "$BUNDLE_ID" --source "$1" --destination "Documents/$2" >/dev/null
    }
    echo "Copying the game ($(du -sh "$GAME/Data" | cut -f1) of Data)..."
    copy "$GAME/Data" Data
    [ -f "$GAME/Oblivion_default.ini" ] && copy "$GAME/Oblivion_default.ini" Oblivion_default.ini
    [ -f "$GAME/Local/Oblivion/Plugins.txt" ] && copy "$GAME/Local/Oblivion/Plugins.txt" Local/Oblivion/Plugins.txt
    [ -d "$GAME/VkShaders" ] && copy "$GAME/VkShaders" VkShaders
fi
[ -n "$LAUNCH" ] && xcrun devicectl device process launch --device "$DEVICE" --terminate-existing --console "$BUNDLE_ID"
echo "Installed $BUNDLE_ID"
