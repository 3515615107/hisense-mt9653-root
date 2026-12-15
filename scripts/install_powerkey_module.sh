#!/data/data/com.termux/files/usr/bin/bash
# Install (or update) the power-key screen-only APatch module on the TV and
# persist the STR-disable properties.  Reboot the TV afterwards to activate.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ADB_SERIAL="${ADB_SERIAL:-192.168.1.155:5555}"
ZIP="$ROOT/build/powerkey_screenoff.zip"

if [ ! -f "$ZIP" ]; then
    "$ROOT/scripts/build_powerkey_module.sh"
fi

adb -s "$ADB_SERIAL" push "$ZIP" /data/local/tmp/powerkey_screenoff.zip
adb -s "$ADB_SERIAL" shell "su -c '/data/adb/apd module install /data/local/tmp/powerkey_screenoff.zip'"
adb -s "$ADB_SERIAL" shell "su -c 'setprop persist.sys.str_default_switch 0; setprop persist.sys.str_user_switch 0; settings put global str_switch_enabled 0; setprop persist.sys.tvbox.enable 1'"
echo "Installed. Reboot the TV to activate the module and new keylayout."
