#!/data/data/com.termux/files/usr/bin/bash
# Restore stock boot_a from backup. Usage: restore_boot.sh <stock_boot_a.img> [adb_serial]
set -euo pipefail
cd "$(dirname "$0")/.."
./scripts/flash_via_adb.sh "$1" "${2:-${ADB_SERIAL:-192.168.1.155:5555}}"
echo "stock boot_a written; reboot to restore stock behaviour (root + net fastboot gone)"
