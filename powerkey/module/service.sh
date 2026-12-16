#!/system/bin/sh
MODDIR=${0%/*}
# Keep the module self-contained: apply all power-key related persistent
# settings on every boot (STR off + standby selection menu path for long press).
setprop persist.sys.str_default_switch 0
setprop persist.sys.str_user_switch 0
setprop persist.sys.tvbox.enable 1

# Settings provider may not be ready yet in late_start service; wait for boot.
(
    i=0
    while [ "$(getprop sys.boot_completed)" != "1" ] && [ "$i" -lt 120 ]; do
        sleep 1
        i=$((i + 1))
    done
    sleep 2
    /system/bin/settings put global str_switch_enabled 0
) &

BIN="$MODDIR/powerkey_screenoff"
[ -x "$BIN" ] || exit 0
nohup "$BIN" >/dev/null 2>&1 < /dev/null &
