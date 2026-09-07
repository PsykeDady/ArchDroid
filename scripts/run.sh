#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/device.sh"
run_id="${1:-manual-$(date -u +%Y%m%dT%H%M%SZ)}"
[[ "$run_id" =~ ^[A-Za-z0-9_-]+$ ]] || { echo 'Invalid run ID' >&2; exit 1; }
adb shell am force-stop it.archdroid.diagnostics
adb shell input keyevent KEYCODE_WAKEUP
sleep 1
adb shell wm dismiss-keyguard
adb shell am start -W -n it.archdroid.diagnostics/.MainActivity --es run_id "$run_id"
