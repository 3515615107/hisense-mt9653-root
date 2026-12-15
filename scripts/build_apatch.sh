#!/data/data/com.termux/files/usr/bin/bash
# Build the current APatch-root + network-fastboot boot image:
#   1) no-adb-root network fastboot boot image (stock cmdline, no debug ramdisk)
#   2) patch kernel with KernelPatch 0.14.0 kptools + kpimg-android
# Usage: SUPERKEY='YourStrongKey123' ./scripts/build_apatch.sh [device_dump_dir]
set -euo pipefail
cd "$(dirname "$0")/.."
ASSETS="${1:-device_dump}"
SUPERKEY="${SUPERKEY:-${APATCH_SUPERKEY:-}}"
if [ -z "$SUPERKEY" ]; then
  echo "Set SUPERKEY env var (8-63 chars letters+digits, no special chars)" >&2
  exit 1
fi
KP_VERSION="${KP_VERSION:-0.14.0}"
KP_DIR="build/kp"
mkdir -p "$KP_DIR" build
if [ ! -x "$KP_DIR/kptools-android" ]; then
  echo "Downloading KernelPatch $KP_VERSION kptools-android / kpimg-android ..."
  curl -fL --retry 3 -o "$KP_DIR/kptools-android" \
    "https://github.com/bmax121/KernelPatch/releases/download/${KP_VERSION}/kptools-android"
  chmod +x "$KP_DIR/kptools-android"
fi
if [ ! -f "$KP_DIR/kpimg-android" ]; then
  curl -fL --retry 3 -o "$KP_DIR/kpimg-android" \
    "https://github.com/bmax121/KernelPatch/releases/download/${KP_VERSION}/kpimg-android"
fi
make -C netcfg
python3 tools/build_patched_boot.py --no-adb-root \
  --stock-boot "$ASSETS/boot_a.img" \
  --gmac-module "$ASSETS/mtk_gmac_mt5896.ko" \
  --netcfg netcfg/netcfg \
  -o build/boot_noroot_net.img
"$KP_DIR/kptools-android" -p --image build/boot_noroot_net.img \
  --skey "$SUPERKEY" --kpimg "$KP_DIR/kpimg-android" \
  --out build/boot_apatch.img
sha256sum build/boot_noroot_net.img build/boot_apatch.img
