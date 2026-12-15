#!/system/bin/sh
MODDIR=${0%/*}
BIN="$MODDIR/powerkey_screenoff"
[ -x "$BIN" ] || exit 0
nohup "$BIN" >/dev/null 2>&1 < /dev/null &
