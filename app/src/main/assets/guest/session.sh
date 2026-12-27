#!/bin/bash
# ArchDroid guest session, started inside a private dbus-run-session.
#
#   Plasma (Wayland clients) -> kwin_wayland (official, nested Wayland backend,
#   OpenGL on Mesa llvmpipe via udmabuf-shim) -> archdroid-display (host compositor)
#   -> Android app (DisplayView, Unix socket /tmp/archdroid-run/display.sock)
#
# ARCHDROID_SCALE comes from the app panel ("Scala desktop"); fractional allowed.
# The nested KWin takes its scale from the host (fractional-scale-v1). A scale chosen
# in Plasma's display settings reaches the host through kwin-hooks.so and the control
# socket; the host applies it live and reports it to the app, which keeps it.
set -uo pipefail
# Runs as the user chosen in the app (setpriv inside PRoot) or as root.
scale=${ARCHDROID_SCALE:-2}
[[ $scale =~ ^[0-9]+(\.[0-9]+)?$ ]] && awk -v s="$scale" 'BEGIN {exit !(s >= 1 && s <= 3)}' || scale=2
restore=${ARCHDROID_RESTORE:-0}
unset ARCHDROID_RESTORE
export XDG_RUNTIME_DIR=/tmp/archdroid-run
export LANG=C.UTF-8 QT_FORCE_STDERR_LOGGING=1 QT_LOGGING_TO_CONSOLE=1
export XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=KDE KDE_FULL_SESSION=true KDE_SESSION_VERSION=6
# Clients draw on the CPU (Qt Quick software renderer, shm buffers): cheaper than llvmpipe per client.
export QT_QUICK_BACKEND=software
lib=/usr/local/lib/archdroid
rm -rf "$XDG_RUNTIME_DIR"
mkdir -p "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
cd "$HOME"
run=$XDG_RUNTIME_DIR
# Plasma stores the parts of a global theme (colours, icons, widget style, window decoration,
# cursors) as defaults in ~/.config/kdedefaults and expects startplasma, unused here, to put that
# folder in the configuration path. Without it an applied theme is mostly ignored. Before KWin.
mkdir -p "$HOME/.config/kdedefaults"
# ArchDroid's own defaults, under the user's settings: Dolphin shows the full path in its title,
# which is how archdroid-session knows the open folder.
mkdir -p "$lib/xdg"
printf '[General]\nShowFullPathInTitlebar=true\n' >"$lib/xdg/dolphinrc"
export XDG_CONFIG_DIRS="$HOME/.config/kdedefaults:$lib/xdg:${XDG_CONFIG_DIRS:-/etc/xdg}"
pids=()
trap 'kill "${pids[@]}" 2>/dev/null || true' EXIT
fail() { echo "ERROR: $1"; [[ -n ${2:-} ]] && tail -30 "$2"; exit "${3:-10}"; }

# Assets are recopied on every start; only changed sources are rebuilt.
bash "$lib/build-native.sh" >"$run/build.log" 2>&1 || fail "native helpers do not build" "$run/build.log" 13

# KWin on the GPU when it proves able to (gpu-probe.c), otherwise on the processor.
# `touch ~/.archdroid-no-gpu` forces the processor.
gpu=0 ready=0 coherent=0
if [[ -e $HOME/.archdroid-no-gpu ]]; then
    echo "KWin GPU: turned off by ~/.archdroid-no-gpu"
elif [[ -x $lib/gpu-probe ]] && GALLIUM_DRIVER=zink timeout 15 "$lib/gpu-probe" >"$run/gpu-probe.log" 2>&1 \
    && grep -q '^renderer: zink.*Turnip' "$run/gpu-probe.log" && grep -q '^DMABUF_IMPORT_OK' "$run/gpu-probe.log"; then
    gpu=1
    grep -q '^COHERENT' "$run/gpu-probe.log" && coherent=1
fi

ARCHDROID_SCALE=$scale ARCHDROID_DISPLAY_SOCKET=$run/display.sock ARCHDROID_CONTROL_SOCKET=$run/control.sock \
    ARCHDROID_SCALE_FILE=$run/scale \
    ARCHDROID_HOST_DISPLAY=archdroid-host ARCHDROID_DMABUF_COHERENT=$coherent \
    "$lib/archdroid-display" >"$run/display.log" 2>&1 &
pids+=($!)
for ((n = 0; n < 50; n++)); do
    [[ -S $run/archdroid-host && -S $run/display.sock ]] && break
    kill -0 "${pids[0]}" 2>/dev/null || fail "archdroid-display exited" "$run/display.log" 14
    sleep 0.2
done
[[ -S $run/archdroid-host ]] || fail "archdroid-display socket not ready" "$run/display.log" 14
echo "archdroid-display: ACTIVE (scale $scale)"

# Browsers and other per-login settings, before KWin: programs it starts (global shortcuts)
# need them too. Also for terminals through /etc/profile.d.
cp "$lib/archdroid-env.sh" /etc/profile.d/archdroid.sh
# Language (after archdroid-display, whose protocol needs "." decimals): generate the chosen
# locale if missing; archdroid.sh below then keeps these values.
eval "$(bash "$lib/archdroid-locale.sh" --generate 2>"$run/locale.log")"
cat "$run/locale.log"
echo "Language: LANG=$LANG LANGUAGE=${LANGUAGE:-}"
. /etc/profile.d/archdroid.sh
# kwin-hooks.so gives kwin's children ARCHDROID_CHILD_PRELOAD; Xwayland, found through PATH,
# gets kwin's full preload back from this wrapper (it renders on the same fake udmabuf device).
kwin_preload="$lib/udmabuf-shim.so:$lib/kwin-hooks.so:$lib/udev-nested.so"
mkdir -p "$lib/kwin-bin"
printf '#!/bin/sh\nunset GALLIUM_DRIVER ARCHDROID_GPU_BUFFERS\nLD_PRELOAD="$ARCHDROID_XWAYLAND_PRELOAD" exec /usr/bin/Xwayland "$@"\n' >"$lib/kwin-bin/Xwayland"
chmod 755 "$lib/kwin-bin/Xwayland"
# Per-app exceptions to the session environment, found first through PATH (launchers, terminal).
# Kamoso's viewfinder is qml6glsink: it needs Qt Quick on OpenGL, not the software renderer.
mkdir -p "$lib/app-bin"
printf '#!/bin/sh\nunset QT_QUICK_BACKEND\nexec /usr/bin/kamoso "$@"\n' >"$lib/app-bin/kamoso"
chmod 755 "$lib/app-bin/kamoso"
export PATH="$lib/app-bin:$PATH"

# Diagnostic: `touch ~/.archdroid-gdb` (gdb installed) logs a backtrace on crash.
debugger=()
if [[ -e $HOME/.archdroid-gdb ]] && command -v gdb >/dev/null; then
    debugger=(gdb -q -batch -ex "set debuginfod enabled off" -ex "handle SIGPIPE nostop noprint" -ex run -ex "bt 30" --args)
fi
xwayland=()
command -v Xwayland >/dev/null && xwayland=(--xwayland)
start_kwin() {
    local settings=()
    ((gpu)) && settings=(GALLIUM_DRIVER=zink ARCHDROID_GPU_BUFFERS=1)
    env "${settings[@]}" WAYLAND_DISPLAY=archdroid-host ARCHDROID_CONTROL_SOCKET=$run/control.sock ARCHDROID_SCALE_FILE=$run/scale \
        LD_PRELOAD="$kwin_preload" ARCHDROID_XWAYLAND_PRELOAD="$kwin_preload" \
        ARCHDROID_CHILD_PRELOAD="$lib/udev-nested.so" PATH="$lib/kwin-bin:$PATH" \
        "${debugger[@]}" kwin_wayland --wayland-display=archdroid-host --socket=wayland-0 --scale="$scale" \
        --no-lockscreen "${xwayland[@]}" >"$run/kwin.log" 2>&1 &
    kwin_pid=$!
    ready=0
    for ((n = 0; n < $1; n++)); do
        kill -0 "$kwin_pid" 2>/dev/null || return 1
        if WAYLAND_DISPLAY=wayland-0 LD_PRELOAD=$lib/udev-nested.so timeout 3 wayland-info >/dev/null 2>&1; then
            ready=1
            return 0
        fi
        sleep 1
    done
    return 1
}
if ((gpu)) && ! start_kwin 25; then
    echo "WARNING: KWin did not start on the GPU, using the processor"
    cp "$run/kwin.log" "$run/kwin-gpu-failed.log"
    kill -9 "$kwin_pid" 2>/dev/null
    wait "$kwin_pid" 2>/dev/null
    rm -f "$run/wayland-0" "$run/wayland-0.lock"
    gpu=0
fi
((ready)) || start_kwin 90 || kill -0 "$kwin_pid" 2>/dev/null || fail "kwin_wayland exited" "$run/kwin.log" 11
pids+=($kwin_pid)
export WAYLAND_DISPLAY=wayland-0 LD_PRELOAD=$lib/udev-nested.so
((ready)) || fail "KWin Wayland socket not ready" "$run/kwin.log" 12
grep -m1 -i "compositing" "$run/kwin.log" || true
echo "KWin Wayland: ACTIVE ($( ((gpu)) && echo GPU || echo processor))"
# KWin tells only its own children which X11 display it serves: programs started from the Plasma
# menu need it too. Its lock files hold its process id.
for lock in /tmp/.X*-lock; do
    [[ -e $lock && $(tr -d ' \n' <"$lock") == "$kwin_pid" ]] || continue
    display=${lock#/tmp/.X}
    export DISPLAY=:${display%-lock}
    echo "X11 programs: DISPLAY=$DISPLAY"
    break
done
export QT_QPA_PLATFORM=wayland

# Battery and network: private system bus + archdroid-upower (Solid -> Plasma battery applet), fed by
# the app's /tmp/archdroid-battery, and archdroid-network. Optional: the desktop starts without it.
mkdir -p /run/dbus
rm -f /run/dbus/system_bus_socket
dbus-daemon --config-file="$lib/archdroid-system-bus.conf" --nofork --nopidfile >"$run/system-bus.log" 2>&1 &
pids+=($!)
for ((n = 0; n < 25; n++)); do [[ -S /run/dbus/system_bus_socket ]] && break; sleep 0.2; done
if [[ -S /run/dbus/system_bus_socket ]]; then
    ARCHDROID_BATTERY_FILE=/tmp/archdroid-battery "$lib/archdroid-upower" >"$run/upower.log" 2>&1 &
    pids+=($!)
    # Network state and traffic of Android for Plasma, instead of NetworkManager (NetStat.java).
    if [[ -x $lib/archdroid-network ]]; then
        ARCHDROID_NETWORK_FILE=/tmp/archdroid-network "$lib/archdroid-network" >"$run/network.log" 2>&1 &
        pids+=($!)
    fi
else
    echo "WARNING: system bus not started, no battery and network in Plasma"; tail -5 "$run/system-bus.log"
fi
# PowerDevil: Plasma's battery applet appears only once org.kde.Solid.PowerManagement is on
# the session bus. Android owns screen sleep and there is no logind, so its idle and
# critical-battery actions start disabled (written once: Plasma's settings may change it).
if [[ ! -e $HOME/.config/powerdevilrc ]]; then
    mkdir -p "$HOME/.config"
    {
        for profile in AC Battery LowBattery; do
            printf '[%s][Display]\nDimDisplayWhenIdle=false\nTurnOffDisplayWhenIdle=false\n\n' "$profile"
            printf '[%s][SuspendAndShutdown]\nAutoSuspendAction=0\n\n' "$profile"
        done
        printf '[BatteryManagement]\nBatteryCriticalAction=0\n'
    } >"$HOME/.config/powerdevilrc"
fi
if [[ -x /usr/lib/org_kde_powerdevil ]]; then
    /usr/lib/org_kde_powerdevil >"$run/powerdevil.log" 2>&1 &
    pids+=($!)
fi
# Sound: PipeWire with two FIFOs served by the app (archdroid-audio.conf, AudioBridge.java):
# "Android" speaker sink and "Microfono Android" source. pipewire-pulse serves Plasma's
# volume applet and PulseAudio clients. Optional: the desktop starts without it.
# PipeWire's real-time module, loaded in every program with sound (plasmashell too), cannot get
# real-time priority on Android but leaves RLIMIT_RTTIME at 0. Everything started from the Plasma
# menu inherits that, and the kernel may then SIGKILL it at any moment (games did). Keep it off.
if command -v pipewire >/dev/null && command -v wireplumber >/dev/null; then
    for kind in pipewire pipewire-pulse client client-rt; do
        mkdir -p "/etc/pipewire/$kind.conf.d"
        echo 'context.properties = { module.rt = false }' >"/etc/pipewire/$kind.conf.d/40-archdroid-no-rt.conf"
    done
    cp "$lib/archdroid-audio.conf" /etc/pipewire/pipewire.conf.d/50-archdroid.conf
    pipewire >"$run/pipewire.log" 2>&1 &
    pids+=($!)
    for ((n = 0; n < 25; n++)); do [[ -S $run/pipewire-0 ]] && break; sleep 0.2; done
    if [[ -S $run/pipewire-0 ]]; then
        wireplumber >"$run/wireplumber.log" 2>&1 &
        pids+=($!)
        if command -v pipewire-pulse >/dev/null; then
            pipewire-pulse >"$run/pipewire-pulse.log" 2>&1 &
            pids+=($!)
        fi
        # Webcams: one node per Android camera, frames from the app (CameraBridge.java, same
        # file names); each Android camera is open only while a program streams from its node.
        if [[ -x $lib/archdroid-camera ]]; then
            for cam in "front:Fotocamera frontale" "back:Fotocamera posteriore"; do
                id=${cam%%:*}
                ARCHDROID_CAMERA_FIFO=$run/camera-$id-in ARCHDROID_CAMERA_STATE=$run/camera-$id-state \
                    ARCHDROID_CAMERA_NAME=archdroid-camera-$id ARCHDROID_CAMERA_DESCRIPTION="${cam#*:}" \
                    "$lib/archdroid-camera" >"$run/camera-$id.log" 2>&1 &
                pids+=($!)
            done
        fi
    else
        echo "WARNING: PipeWire not started, no sound"; tail -5 "$run/pipewire.log"
    fi
fi
dbus-update-activation-environment PATH WAYLAND_DISPLAY XDG_RUNTIME_DIR XDG_CONFIG_DIRS XDG_CURRENT_DESKTOP XDG_SESSION_TYPE \
    ${DISPLAY:+DISPLAY} QT_QPA_PLATFORM QT_QUICK_BACKEND LD_PRELOAD KDE_FULL_SESSION KDE_SESSION_VERSION \
    MOZ_SHM_NO_SEALS MOZ_DISABLE_CONTENT_SANDBOX MOZ_DISABLE_GMP_SANDBOX MOZ_DISABLE_RDD_SANDBOX \
    MOZ_DISABLE_SOCKET_PROCESS_SANDBOX MOZ_DISABLE_UTILITY_SANDBOX QTWEBENGINE_DISABLE_SANDBOX ELECTRON_DISABLE_SANDBOX MESA_VK_WSI_DEBUG \
    $(compgen -e | grep -E '^(LANG|LANGUAGE|LC_[A-Z]+)$')
/usr/lib/kactivitymanagerd >"$run/activities.log" 2>&1 &
pids+=($!)
owned() {
    dbus-send --session --print-reply --dest=org.freedesktop.DBus /org/freedesktop/DBus \
        org.freedesktop.DBus.NameHasOwner string:"$1" 2>/dev/null | grep -q 'boolean true'
}
for ((n = 0; n < 30; n++)); do owned org.kde.ActivityManager && break; sleep 1; done
owned org.kde.ActivityManager || echo "WARNING: ActivityManager not registered"
plasmashell >"$run/plasmashell.log" 2>&1 &
pids+=($!)
for ((n = 0; n < 150; n++)); do owned org.kde.plasmashell && break; sleep 1; done
if owned org.kde.plasmashell; then
    echo "plasmashell: ACTIVE"
    date +%s >"$run/ready"
    # Remembers the open programs; with ARCHDROID_RESTORE=1 (from the app) reopens the last ones.
    if [[ -x $lib/archdroid-session ]]; then
        ARCHDROID_RESTORE=$restore "$lib/archdroid-session" "$lib/archdroid-session.js" >"$run/session.log" 2>&1 &
        pids+=($!)
    fi
else
    echo "ERROR: plasmashell not registered"; tail -30 "$run/plasmashell.log"
fi
wait "$kwin_pid"
code=$?
echo "kwin_wayland exited with $code"
# Killed (by Android, out of memory) or crashed: tell the app it was not a logout.
case $code in 134 | 135 | 137 | 139) exit "$code" ;; esac
exit 0
