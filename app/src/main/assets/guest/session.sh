#!/bin/bash
# ArchDroid guest session, started inside a private dbus-run-session.
# KWin Wayland runs nested in the Android-side X server (DISPLAY=:1) and
# composites in software; Plasma clients are native Wayland.
set -uo pipefail
# Verified baseline (docs/display-geometry-progress.md): the KWin output must be
# exactly the X root offered by Termux:X11 (3000x1652 on the ROD2-W09) at scale 1.
# The size is read from the live display instead of being hard-coded.
# ARCHDROID_SCALE comes from the app panel ("Scala desktop"); fractional allowed.
scale=${ARCHDROID_SCALE:-1}
[[ $scale =~ ^[0-9]+(\.[0-9]+)?$ ]] && awk -v s="$scale" 'BEGIN {exit !(s >= 1 && s <= 3)}' || scale=1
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
# KWin sizes the X11 window as logical size * scale: pass the logical size.
logical_w=$(awk -v v="$width" -v s="$scale" 'BEGIN {printf "%d", v / s + 0.5}')
logical_h=$(awk -v v="$height" -v s="$scale" 'BEGIN {printf "%d", v / s + 0.5}')
echo "X11 screen ${width}x${height}, scale $scale, logical ${logical_w}x${logical_h}"
export WAYLAND_DISPLAY=wayland-0
# KWin 6.7 ignores --scale: the output scale comes from kwinoutputconfig.json
# (written by Plasma's display settings, kscreen) or from a DPI guess (= 1 here,
# no physical size) when nothing is saved (OutputConfigurationStore::chooseScale).
# The app's scale seeds a missing config and overrides it only right after it
# was changed in the app panel (ARCHDROID_SCALE_FORCE=1).
cfg=/root/.config/kwinoutputconfig.json
mkdir -p /root/.config
if [[ -s $cfg ]] && grep -q '"scale"' "$cfg"; then
    [[ ${ARCHDROID_SCALE_FORCE:-0} == 1 ]] && sed -i -E "s/(\"scale\": *)[0-9.]+/\1$scale/" "$cfg"
else
    printf '[{"name": "outputs", "data": [{"connectorName": "X11-0", "scale": %s}]}]\n' "$scale" >"$cfg"
fi
echo "KWin output scale: $(grep -o '"scale": *[0-9.]*' "$cfg" | head -1)"
# Follow X root resizes (rotation): no window manager on :1 resizes KWin's window.
lib=/usr/local/lib/archdroid
# Assets are recopied on every start, so rebuild only when the source changed.
if [[ ! -x $lib/archdroid-fit ]] || ! cmp -s "$lib/archdroid-fit.c" "$lib/archdroid-fit.built.c"; then
    if gcc -O2 -o "$lib/archdroid-fit" "$lib/archdroid-fit.c" -lX11; then
        cp "$lib/archdroid-fit.c" "$lib/archdroid-fit.built.c"
    else
        echo "WARNING: archdroid-fit build failed"
    fi
fi
# Diagnostic: `touch /root/.archdroid-gdb` (gdb installed) logs a backtrace on crash.
debugger=()
if [[ -e /root/.archdroid-gdb ]] && command -v gdb >/dev/null; then
    debugger=(gdb -q -batch -ex "set debuginfod enabled off" -ex "handle SIGPIPE nostop noprint" -ex run -ex "bt 30" --args)
fi
"${debugger[@]}" kwin_wayland --x11-display=:1 --socket="$WAYLAND_DISPLAY" --width="$logical_w" --height="$logical_h" \
    --scale="$scale" --no-lockscreen >"$XDG_RUNTIME_DIR/kwin.log" 2>&1 &
kwin_pid=$!
fit_pid=
[[ -x $lib/archdroid-fit ]] && { "$lib/archdroid-fit" >"$XDG_RUNTIME_DIR/fit.log" 2>&1 & fit_pid=$!; }
trap 'kill "$kwin_pid" $fit_pid 2>/dev/null || true' EXIT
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
