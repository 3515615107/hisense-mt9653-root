#!/data/data/com.termux/files/usr/bin/bash
# Flash a boot image to boot_a via root ADB (dd). Usage: flash_via_adb.sh <image> [adb_serial]
set -euo pipefail
IMG="$1"
ADB_SERIAL="${2:-${ADB_SERIAL:-192.168.1.155:5555}}"
adb -s "$ADB_SERIAL" shell 'id' | grep -q 'uid=0' || { echo "ADB shell is not root" >&2; exit 1; }
LOCAL_SHA=$(sha256sum "$IMG" | awk '{print $1}')
adb -s "$ADB_SERIAL" push "$IMG" /data/local/tmp/boot_new.img
REMOTE_SHA=$(adb -s "$ADB_SERIAL" shell sha256sum /data/local/tmp/boot_new.img | awk '{print $1}')
[ "$LOCAL_SHA" = "$REMOTE_SHA" ] || { echo "sha mismatch after push" >&2; exit 1; }
adb -s "$ADB_SERIAL" shell 'dd if=/data/local/tmp/boot_new.img of=/dev/block/by-name/boot_a bs=1M 2>&1; sync; sha256sum /dev/block/by-name/boot_a'
