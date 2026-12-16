#!/system/bin/sh
MODDIR=${0%/*}
# Long press (2s) uses ViewService ENTRY; keep 待机选择 so it shows the menu.
setprop persist.sys.tvbox.enable 1
BIN="$MODDIR/powerkey_screenoff"
[ -x "$BIN" ] || exit 0
nohup "$BIN" >/dev/null 2>&1 < /dev/null &
