#!/data/data/com.termux/files/usr/bin/bash
# Flash a boot image to boot_a via ADB (direct root or APatch/jail su). Verifies sha256.
# Usage: flash_via_adb.sh <image> [adb_serial]
set -euo pipefail
IMG="$1"
ADB_SERIAL="${2:-${ADB_SERIAL:-192.168.1.155:5555}}"
if adb -s "$ADB_SERIAL" shell 'id' | grep -q 'uid=0'; then
  USE_SU=0
elif adb -s "$ADB_SERIAL" shell 'su -c id' 2>/dev/null | grep -q 'uid=0'; then
  USE_SU=1
else
  echo "No root or su available via ADB" >&2; exit 1
fi
LOCAL_SHA=$(sha256sum "$IMG" | awk '{print $1}')
adb -s "$ADB_SERIAL" push "$IMG" /data/local/tmp/boot_new.img
adb -s "$ADB_SERIAL" shell 'chmod 644 /data/local/tmp/boot_new.img'
REMOTE_SHA=$(adb -s "$ADB_SERIAL" shell sha256sum /data/local/tmp/boot_new.img | awk '{print $1}')
[ "$LOCAL_SHA" = "$REMOTE_SHA" ] || { echo "sha mismatch after push" >&2; exit 1; }
if [ "$USE_SU" = "1" ]; then
  adb -s "$ADB_SERIAL" shell "su -c 'dd if=/data/local/tmp/boot_new.img of=/dev/block/by-name/boot_a bs=1M; sync; sha256sum /dev/block/by-name/boot_a'"
else
  adb -s "$ADB_SERIAL" shell 'dd if=/data/local/tmp/boot_new.img of=/dev/block/by-name/boot_a bs=1M; sync; sha256sum /dev/block/by-name/boot_a'
fi
