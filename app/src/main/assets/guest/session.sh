#!/bin/bash
# ArchDroid guest session, started inside a private dbus-run-session.
# KWin Wayland runs nested in the Android-side X server (DISPLAY=:1) and
# composites in software; Plasma clients are native Wayland.
set -uo pipefail
# Verified baseline (docs/display-geometry-progress.md): the KWin output must be
# exactly the X root offered by Termux:X11 (3000x1652 on the ROD2-W09) at scale 1.
# The size is read from the live display instead of being hard-coded.
scale=${ARCHDROID_SCALE:-1}
export DISPLAY=:1 XDG_RUNTIME_DIR=/tmp/archdroid-run
export LANG=C.UTF-8 QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_TO_CONSOLE=1
export KWIN_COMPOSE=Q LIBGL_ALWAYS_SOFTWARE=true GALLIUM_DRIVER=softpipe QT_QUICK_BACKEND=software
export XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=KDE KDE_FULL_SESSION=true KDE_SESSION_VERSION=6
export LD_PRELOAD=/usr/local/lib/archdroid/udev-nested.so
rm -rf "$XDG_RUNTIME_DIR"
mkdir -p "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
cd /root
# Until the Termux:X11 Activity attaches, the root is a 1280x1024 placeholder.
for ((n = 0; n < 40; n++)); do
    geometry=$(xdpyinfo 2>/dev/null | awk '/dimensions:/ {print $2; exit}')
    [[ $geometry =~ ^[0-9]+x[0-9]+$ && $geometry != 1280x1024 ]] && break
    sleep 0.5
done
[[ $geometry =~ ^[0-9]+x[0-9]+$ ]] || { echo "ERROR: X display :1 unavailable"; exit 10; }
width=${geometry%x*} height=${geometry#*x}
echo "X11 screen ${width}x${height}, scale $scale"
export WAYLAND_DISPLAY=wayland-0
# Diagnostic: `touch /root/.archdroid-gdb` (gdb installed) logs a backtrace on crash.
debugger=()
if [[ -e /root/.archdroid-gdb ]] && command -v gdb >/dev/null; then
    debugger=(gdb -q -batch -ex "set debuginfod enabled off" -ex "handle SIGPIPE nostop noprint" -ex run -ex "bt 30" --args)
fi
"${debugger[@]}" kwin_wayland --x11-display=:1 --socket="$WAYLAND_DISPLAY" --width="$((width / scale))" --height="$((height / scale))" \
    --scale="$scale" --no-lockscreen >"$XDG_RUNTIME_DIR/kwin.log" 2>&1 &
kwin_pid=$!
trap 'kill "$kwin_pid" 2>/dev/null || true' EXIT
ready=0
for ((n = 0; n < 60; n++)); do
    kill -0 "$kwin_pid" 2>/dev/null || { echo "ERROR: kwin_wayland exited"; tail -30 "$XDG_RUNTIME_DIR/kwin.log"; exit 11; }
    if timeout 3 wayland-info >/dev/null 2>&1; then ready=1; break; fi
    sleep 1
done
((ready)) || { echo "ERROR: KWin Wayland socket not ready"; tail -30 "$XDG_RUNTIME_DIR/kwin.log"; exit 12; }
echo "KWin Wayland: ACTIVE"
export QT_QPA_PLATFORM=wayland
dbus-update-activation-environment DISPLAY WAYLAND_DISPLAY XDG_RUNTIME_DIR XDG_CURRENT_DESKTOP QT_QPA_PLATFORM \
    LD_PRELOAD LIBGL_ALWAYS_SOFTWARE GALLIUM_DRIVER QT_QUICK_BACKEND
/usr/lib/kactivitymanagerd >"$XDG_RUNTIME_DIR/activities.log" 2>&1 &
owned() {
    dbus-send --session --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus \
        org.freedesktop.DBus.NameHasOwner string:"$1" 2>/dev/null | grep -q 'boolean true'
}
for ((n = 0; n < 30; n++)); do owned org.kde.ActivityManager && break; sleep 1; done
owned org.kde.ActivityManager || echo "WARNING: ActivityManager not registered"
plasmashell >"$XDG_RUNTIME_DIR/plasmashell.log" 2>&1 &
for ((n = 0; n < 90; n++)); do owned org.kde.plasmashell && break; sleep 1; done
if owned org.kde.plasmashell; then
    echo "plasmashell: ACTIVE"
    date +%s >"$XDG_RUNTIME_DIR/ready"
else
    echo "ERROR: plasmashell not registered"; tail -30 "$XDG_RUNTIME_DIR/plasmashell.log"
fi
wait "$kwin_pid"
echo "kwin_wayland exited with $?"
