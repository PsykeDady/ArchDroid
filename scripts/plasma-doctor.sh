#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/termux-shell.sh"
echo '== Plasma Wayland =='
printf 'Android phantom monitor: '
adb shell settings get global settings_enable_monitor_phantom_procs
# Session-owned collector checks D-Bus; this reads its fresh report and probes Wayland.
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-plasma-status'
