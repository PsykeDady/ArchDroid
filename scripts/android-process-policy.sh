#!/usr/bin/env bash
# One-time Android developer setting; never required for each local start.
set -euo pipefail
source "$(dirname "$0")/device.sh"
key=settings_enable_monitor_phantom_procs
serial=$(adb get-serialno)
[[ $serial =~ ^[A-Za-z0-9._:-]+$ ]] || exit 1
state="$(dirname "$0")/../artifacts/android-policy/$serial"
case "${1:-status}" in
status) adb shell settings get global "$key" ;;
apply)
    mkdir -p "$state"
    if [[ ! -f $state/previous ]]; then adb shell settings get global "$key" | tr -d '\r' >"$state/previous"; fi
    adb shell settings put global "$key" false
    ;;
restore)
    previous=$(cat "$state/previous")
    case "$previous" in
    null) adb shell settings delete global "$key" ;;
    true|false) adb shell settings put global "$key" "$previous" ;;
    *) echo 'Unexpected saved value; refusing restore' >&2; exit 1 ;;
    esac
    ;;
*) echo 'usage: android-process-policy.sh status|apply|restore' >&2; exit 2 ;;
esac
