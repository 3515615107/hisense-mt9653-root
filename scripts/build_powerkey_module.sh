#!/data/data/com.termux/files/usr/bin/bash
# Build the APatch module zip for the power-key screen-only feature.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/build/powerkey_module"
ZIP="$ROOT/build/powerkey_screenoff.zip"
CC="${CC:-aarch64-linux-android-clang}"

rm -rf "$OUT"
mkdir -p "$OUT" "$ROOT/build"

cp "$ROOT/powerkey/module/module.prop" \
   "$ROOT/powerkey/module/customize.sh" \
   "$ROOT/powerkey/module/post-fs-data.sh" \
   "$ROOT/powerkey/module/service.sh" \
   "$ROOT/powerkey/Vendor_0018_Product_0001.kl" \
   "$OUT/"

"$CC" -O2 -Wall -Wextra -s -o "$OUT/powerkey_screenoff" \
    "$ROOT/powerkey/powerkey_screenoff.c"

chmod 0755 "$OUT/powerkey_screenoff" "$OUT/post-fs-data.sh" "$OUT/service.sh"
chmod 0644 "$OUT/module.prop" "$OUT/customize.sh" "$OUT/Vendor_0018_Product_0001.kl"

python3 - "$OUT" "$ZIP" <<'PY'
import os
import sys
import zipfile

out_dir, zip_path = sys.argv[1], sys.argv[2]
files = [
    "module.prop",
    "customize.sh",
    "post-fs-data.sh",
    "service.sh",
    "powerkey_screenoff",
    "Vendor_0018_Product_0001.kl",
]
with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
    for name in files:
        path = os.path.join(out_dir, name)
        st = os.stat(path)
        info = zipfile.ZipInfo(name)
        info.external_attr = (st.st_mode & 0xFFFF) << 16
        with open(path, "rb") as f:
            zf.writestr(info, f.read())
print(f"built {zip_path}")
PY
