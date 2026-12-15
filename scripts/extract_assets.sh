#!/data/data/com.termux/files/usr/bin/bash
# Pull the files needed by tools/build_patched_boot.py from a TV over ADB.
# Works with either adb root or APatch su (adb shell uid 2000 + `su -c`).
# Usage: ADB_SERIAL=192.168.1.155:5555 ./scripts/extract_assets.sh [out_dir]
set -euo pipefail
ADB_SERIAL="${ADB_SERIAL:-192.168.1.155:5555}"
OUT="${1:-device_dump}"
mkdir -p "$OUT"

if adb -s "$ADB_SERIAL" shell 'id' | grep -q 'uid=0'; then
  ROOT_CMD="sh -c"
elif adb -s "$ADB_SERIAL" shell 'su -c id' 2>/dev/null | grep -q 'uid=0'; then
  ROOT_CMD="su -c"
else
  echo "No root or su available via ADB on $ADB_SERIAL" >&2
  exit 1
fi

if [ "$ROOT_CMD" = "sh -c" ]; then
  adb -s "$ADB_SERIAL" shell 'dd if=/dev/block/by-name/boot_a of=/data/local/tmp/stock_boot_a.img bs=1M 2>/dev/null; chmod 644 /data/local/tmp/stock_boot_a.img'
else
  adb -s "$ADB_SERIAL" shell "su -c 'dd if=/dev/block/by-name/boot_a of=/data/local/tmp/stock_boot_a.img bs=1M 2>/dev/null; chmod 644 /data/local/tmp/stock_boot_a.img'"
fi
adb -s "$ADB_SERIAL" pull /data/local/tmp/stock_boot_a.img "$OUT/boot_a.img"
adb -s "$ADB_SERIAL" shell 'rm -f /data/local/tmp/stock_boot_a.img'
adb -s "$ADB_SERIAL" pull /system/etc/selinux/plat_sepolicy.cil "$OUT/plat_sepolicy.cil"
adb -s "$ADB_SERIAL" pull /vendor/lib/modules/mtk_gmac_mt5896.ko "$OUT/mtk_gmac_mt5896.ko"
sha256sum "$OUT"/*
