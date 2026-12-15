#!/data/data/com.termux/files/usr/bin/bash
# Convenience wrapper: fastboot over TCP to the TV fastbootd.
# Usage: fastboot_net.sh [tv_ip] <fastboot args...>
set -euo pipefail
TV_IP="${TV_IP:-192.168.1.155}"
if [ $# -gt 0 ] && [[ "$1" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  TV_IP="$1"; shift
fi
exec fastboot -s "tcp:${TV_IP}:5554" "$@"
