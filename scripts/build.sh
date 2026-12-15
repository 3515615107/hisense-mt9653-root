#!/data/data/com.termux/files/usr/bin/bash
# Compile netcfg and build build/boot_a_patched.img from device_dump/ assets.
set -euo pipefail
cd "$(dirname "$0")/.."
ASSETS="${1:-device_dump}"
mkdir -p build
make -C netcfg
python3 tools/build_patched_boot.py \
  --stock-boot "$ASSETS/boot_a.img" \
  --plat-sepolicy "$ASSETS/plat_sepolicy.cil" \
  --gmac-module "$ASSETS/mtk_gmac_mt5896.ko" \
  --netcfg netcfg/netcfg \
  --adb-debug-prop configs/adb_debug.prop \
  -o build/boot_a_patched.img
sha256sum build/boot_a_patched.img
