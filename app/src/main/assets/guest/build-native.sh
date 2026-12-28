#!/bin/bash
# ArchDroid: build the guest-side native helpers from the sources shipped in the APK
# (copied to /usr/local/lib/archdroid on every start). Rebuilds only what changed.
#   archdroid-display  host compositor between kwin_wayland and the Android app
#   udmabuf-shim.so    userspace /dev/udmabuf for KWin's software render device
#   gpu-probe          can the GPU draw into shared memory? (else KWin uses the processor)
#   udev-nested.so     udev monitor fallback for PRoot
#   kwin-hooks.so      glFinish before commits, Plasma display-settings scale -> host
#   archdroid-upower   org.freedesktop.UPower on the private system bus (Android battery)
#   archdroid-network  org.freedesktop.NetworkManager on the same bus (Android network)
#   archdroid-session  remembers and reopens the open programs
#   archdroid-camera   PipeWire "Fotocamera Android" node fed by the app (CameraBridge.java)
set -euo pipefail
lib=/usr/local/lib/archdroid
build=$lib/build
mkdir -p "$build"
protocols=/usr/share/wayland-protocols

# $1 output, $2 stamp source list, rest: command
changed() {
    local out=$1 stamp=$build/$(basename "$1").sum
    shift
    local sum
    sum=$(cat "$@" | sha256sum | cut -d' ' -f1)
    [[ -e $out && -f $stamp && $(<"$stamp") == "$sum" ]] && return 1
    echo "$sum" >"$stamp.new"
    return 0
}
commit() { mv "$build/$(basename "$1").sum.new" "$build/$(basename "$1").sum"; }

if changed "$lib/udev-nested.so" "$lib/udev-nested.c"; then
    gcc -shared -fPIC -O2 -o "$lib/udev-nested.so" "$lib/udev-nested.c" -ldl
    commit "$lib/udev-nested.so"
    echo "built udev-nested.so"
fi
if changed "$lib/udmabuf-shim.so" "$lib/udmabuf-shim.c"; then
    gcc -shared -fPIC -O2 -Wall -o "$lib/udmabuf-shim.so" "$lib/udmabuf-shim.c" -ldl
    commit "$lib/udmabuf-shim.so"
    echo "built udmabuf-shim.so"
fi
if [[ -e /dev/kgsl-3d0 ]] && changed "$lib/gpu-probe" "$lib/gpu-probe.c"; then
    if gcc -O2 -o "$lib/gpu-probe.new" "$lib/gpu-probe.c" -lEGL -lGLESv2; then
        mv "$lib/gpu-probe.new" "$lib/gpu-probe"
        commit "$lib/gpu-probe"
        echo "built gpu-probe"
    fi
fi
if changed "$lib/kwin-hooks.so" "$lib/kwin-hooks.c"; then
    gcc -shared -fPIC -O2 -Wall -o "$lib/kwin-hooks.so" "$lib/kwin-hooks.c" -ldl
    commit "$lib/kwin-hooks.so"
    echo "built kwin-hooks.so"
fi
# Optional program (steam-setup.sh): keep its helper in step with the APK.
if [[ -e $lib/extras/steam ]] && changed "$lib/steam-shim.so" "$lib/steam-shim.c"; then
    gcc -shared -fPIC -O2 -Wall -o "$lib/steam-shim.so.new" "$lib/steam-shim.c" -ldl
    mv "$lib/steam-shim.so.new" "$lib/steam-shim.so"
    commit "$lib/steam-shim.so"
    echo "built steam-shim.so"
fi
# Started directly by the client (steam-shim.c); files copied from the APK are not executable.
chmod 755 "$lib/steam-run.sh"
if [[ -e $lib/extras/steam ]] && changed "$lib/proton-shim.so" "$lib/proton-shim.c"; then
    gcc -shared -fPIC -O2 -Wall -o "$lib/proton-shim.so.new" "$lib/proton-shim.c" -ldl
    mv "$lib/proton-shim.so.new" "$lib/proton-shim.so"
    commit "$lib/proton-shim.so"
    echo "built proton-shim.so"
fi
if [[ -e $lib/extras/steam ]] && changed "$lib/steam-lsof" "$lib/steam-lsof.c"; then
    gcc -O2 -Wall -o "$lib/steam-lsof.new" "$lib/steam-lsof.c"
    mv "$lib/steam-lsof.new" "$lib/steam-lsof"
    commit "$lib/steam-lsof"
    echo "built steam-lsof"
fi
for name in archdroid-upower archdroid-network archdroid-session; do
    changed "$lib/$name" "$lib/$name.c" || continue
    # no pkg-config in the guest: glib's fixed include paths
    gcc -O2 -Wall -Wno-unused-parameter -I/usr/include/glib-2.0 -I/usr/lib/glib-2.0/include \
        -o "$lib/$name.new" "$lib/$name.c" -lgio-2.0 -lgobject-2.0 -lglib-2.0 -lm
    mv "$lib/$name.new" "$lib/$name"
    commit "$lib/$name"
    echo "built $name"
done
if [[ -d /usr/include/pipewire-0.3 ]] && changed "$lib/archdroid-camera" "$lib/archdroid-camera.c"; then
    gcc -O2 -Wall -I/usr/include/pipewire-0.3 -I/usr/include/spa-0.2 -D_REENTRANT \
        -o "$lib/archdroid-camera.new" "$lib/archdroid-camera.c" -lpipewire-0.3 -lpthread
    mv "$lib/archdroid-camera.new" "$lib/archdroid-camera"
    commit "$lib/archdroid-camera"
    echo "built archdroid-camera"
fi

xml=(
    "$protocols/stable/xdg-shell/xdg-shell.xml"
    "$protocols/stable/viewporter/viewporter.xml"
    "$protocols/stable/presentation-time/presentation-time.xml"
    "$protocols/stable/linux-dmabuf/linux-dmabuf-v1.xml"
    "$protocols/staging/single-pixel-buffer/single-pixel-buffer-v1.xml"
    "$protocols/staging/fractional-scale/fractional-scale-v1.xml"
    "$protocols/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml"
    "$protocols/unstable/pointer-gestures/pointer-gestures-unstable-v1.xml"
)
if changed "$lib/archdroid-display" "$lib/archdroid-display.c" "${xml[@]}"; then
    sources=("$lib/archdroid-display.c")
    for file in "${xml[@]}"; do
        name=$(basename "$file" .xml)
        wayland-scanner server-header "$file" "$build/$name-protocol.h"
        wayland-scanner private-code "$file" "$build/$name-protocol.c"
        sources+=("$build/$name-protocol.c")
    done
    gcc -O2 -Wall -I"$build" -o "$lib/archdroid-display.new" "${sources[@]}" \
        -lwayland-server -lxkbcommon -lm
    mv "$lib/archdroid-display.new" "$lib/archdroid-display"
    commit "$lib/archdroid-display"
    echo "built archdroid-display"
fi
echo ARCHDROID_NATIVE_OK
