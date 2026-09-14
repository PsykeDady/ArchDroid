#!/usr/bin/env bash
# Read-only geometry report for Android -> Termux:X11 -> KWin -> Wayland.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
out="$ROOT/artifacts/display-geometry/$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "$out"
probe() {
    local name=$1 rc=0
    shift
    "$@" >"$out/$name.txt" 2>&1 || rc=$?
    printf '%s exit=%s\n' "$name" "$rc" | tee -a "$out/status.txt"
}
probe android-wm adb shell 'wm size; wm density; dumpsys display | grep -E "mOverrideDisplayInfo|mBaseDisplayInfo|DisplayDeviceInfo" | head -8'
probe android-activity adb shell 'dumpsys window windows | grep -A 30 -B 5 "com.termux.x11/.MainActivity" | head -80'
probe x11 arch_exec 'DISPLAY=:1 xdpyinfo; if command -v xrandr >/dev/null; then DISPLAY=:1 xrandr --verbose; else echo "xrandr: MISSING"; fi; DISPLAY=:1 xwininfo -root -tree'
probe wayland arch_exec 'XDG_RUNTIME_DIR=/tmp/archdroid-plasma WAYLAND_DISPLAY=wayland-plasma kscreen-doctor -o; XDG_RUNTIME_DIR=/tmp/archdroid-plasma WAYLAND_DISPLAY=wayland-plasma wayland-info'
probe kwin-support termux_sh 'cat files/usr/tmp/archdroid-plasma/support.txt'
probe kwin-environment termux_sh 'for pid in $(pidof kwin_wayland 2>/dev/null); do echo "PID=$pid"; tr "\\000" "\\n" < "/proc/$pid/environ" | grep -E "^(QT|DISPLAY|WAYLAND|XDG_|GDK|XFT|XCURSOR)" || true; done'
probe controller-config sed -n '/kwin_wayland /p' "$ROOT/tablet/plasma-session"
echo "Evidence: $out"
