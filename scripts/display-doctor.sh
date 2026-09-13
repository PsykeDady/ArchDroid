#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
echo '== Termux:X11 display =='
if adb shell pm path com.termux.x11 >/dev/null 2>&1; then
    echo 'Android app: INSTALLED'
    adb shell dumpsys package com.termux.x11 | sed -n 's/^[[:space:]]*versionName=/versionName=/p' | head -1
else
    echo 'Android app: MISSING'; exit 1
fi
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; printf "Companion: "; dpkg-query -W termux-x11-nightly; arch-gui-doctor'
echo 'Android process/activity:'
adb shell ps -A | grep 'termux-x11 com.termux.x11' || echo INACTIVE
adb shell dumpsys activity activities | grep -m1 'mResumedActivity\|topResumedActivity' || true
echo 'No legacy-drawing/force-bgra flags are configured.'
