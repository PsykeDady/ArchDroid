#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
restore_resolution() {
    termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; timeout 8 termux-x11-preference displayResolutionMode:native' >/dev/null 2>&1 || true
}
capture_screen() {
    local target=$1
    local attempt
    for attempt in {1..8}; do
        if adb exec-out screencap -p > "$target" && file "$target" | grep -q 'PNG image data'; then
            return 0
        fi
        sleep 1
    done
    echo "ERROR: Android screencap did not produce a PNG: $target" >&2
    return 1
}
trap restore_resolution EXIT
run_id="$(date -u +%Y%m%dT%H%M%SZ)-$$"
evidence="$ROOT/artifacts/display/$run_id"
mkdir -p "$evidence"
exec > >(tee "$evidence/cycle.log") 2>&1
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-gui-stop >/dev/null 2>&1 || true; arch-gui-start'
adb shell input keyevent KEYCODE_WAKEUP
adb shell wm dismiss-keyguard
adb shell am start -W --user 0 -n com.termux.x11/com.termux.x11.MainActivity
sleep 3
"$ROOT/scripts/display-doctor.sh" | tee "$evidence/status-started.txt"
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-start /bin/sh -ec '\''DISPLAY=:1 xdpyinfo | grep dimensions; DISPLAY=:1 xwininfo -root -tree'\''' > "$evidence/x11-tree.txt"
capture_screen "$evidence/screen-started.png"
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; timeout 8 termux-x11-preference displayResolutionMode:custom displayResolutionCustom:1280x1024'
sleep 2
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-start /bin/sh -ec '\''DISPLAY=:1 xdpyinfo | grep dimensions'\''' > "$evidence/dimensions-custom.txt"
grep -q '1280x1024' "$evidence/dimensions-custom.txt"
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; timeout 8 termux-x11-preference displayResolutionMode:native'
sleep 2
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-start /bin/sh -ec '\''DISPLAY=:1 xdpyinfo | grep dimensions'\''' > "$evidence/dimensions-restored.txt"
grep -qv '1280x1024' "$evidence/dimensions-restored.txt"
# Close only the Activity. Upstream documents that the server process remains.
adb shell am broadcast -a com.termux.x11.ACTION_STOP -p com.termux.x11 >/dev/null
sleep 1
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-gui-status' > "$evidence/status-activity-closed.txt"
adb shell am start --user 0 -n com.termux.x11/com.termux.x11.MainActivity >/dev/null
sleep 2
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-gui-status' > "$evidence/status-activity-reopened.txt"
capture_screen "$evidence/screen-reopened.png"
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-gui-stop; arch-gui-start' > "$evidence/restart.txt"
adb shell input keyevent KEYCODE_WAKEUP
adb shell wm dismiss-keyguard
adb shell am start -W --user 0 -n com.termux.x11/com.termux.x11.MainActivity >/dev/null
sleep 2
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-gui-status' >> "$evidence/restart.txt"
capture_screen "$evidence/screen-restarted.png"
trap - EXIT
echo "PASS-AUTOMATED display-cycle evidence=$evidence"
