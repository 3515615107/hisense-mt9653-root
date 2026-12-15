#!/system/bin/sh
MODDIR=${0%/*}
SRC="$MODDIR/Vendor_0018_Product_0001.kl"
DST=/vendor/usr/keylayout/Vendor_0018_Product_0001.kl
[ -f "$SRC" ] || exit 0
[ -f "$DST" ] || exit 0
if grep -qE "^key[[:space:]]+116[[:space:]]+FUNCTION" "$DST" 2>/dev/null; then
    exit 0
fi
if /system/bin/mount --bind "$SRC" "$DST"; then
    echo "mounted $SRC -> $DST" >> "$MODDIR/post-fs-data.log"
else
    echo "mount failed $SRC -> $DST" >> "$MODDIR/post-fs-data.log"
fi
