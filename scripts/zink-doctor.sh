#!/usr/bin/env bash
# Read-only comparison of system llvmpipe and private Zink/Turnip/KGSL.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
out="$ROOT/artifacts/zink/$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "$out"
probe() { local name=$1 rc=0; shift; "$@" >"$out/$name.txt" 2>&1 || rc=$?; printf '%s exit=%s\n' "$name" "$rc" | tee -a "$out/status.txt"; }

probe baseline "$ROOT/scripts/arch-exec.sh" /bin/sh -c 'DISPLAY=:1 timeout 20 glxinfo -B'
probe build "$ROOT/scripts/arch-exec.sh" /bin/sh -c 'p=/root/.local/archdroid-gpu/mesa-26.2.2-kgsl; meson configure "$p/work/build" | grep -E "gallium-drivers|vulkan-drivers|freedreno-kmds|opengl |egl |glx "'
probe zink-surfaceless env EGL_PLATFORM=surfaceless "$ROOT/scripts/zink-run.sh" timeout 30 eglinfo -s
probe zink-x11 env EGL_PLATFORM=x11 "$ROOT/scripts/zink-run.sh" timeout 30 eglinfo -s
probe zink-strace env EGL_PLATFORM=surfaceless "$ROOT/scripts/zink-run.sh" /bin/sh -c 'strace -f -e trace=openat,ioctl -o /tmp/archdroid-zink.strace timeout 30 eglinfo -s >/tmp/archdroid-zink-eglinfo.txt 2>&1; rc=$?; cat /tmp/archdroid-zink-eglinfo.txt; grep -E "kgsl|/dev/dri|ioctl" /tmp/archdroid-zink.strace || true; exit $rc'
probe zink-render "$ROOT/scripts/zink-gl-probe.sh"

if grep -qi llvmpipe "$out/baseline.txt"; then echo 'BASELINE: llvmpipe software'; else echo 'BASELINE: unresolved'; fi
if grep -qi 'zink Vulkan.*Turnip Adreno.*735' "$out/zink-surfaceless.txt" && grep -q '/dev/kgsl-3d0' "$out/zink-strace.txt"; then
    if grep -qi 'READBACK_RGBA=32,128,223,255' "$out/zink-render.txt"; then
        echo 'CLASSIFICATION: D — OpenGL hardware rendering succeeded (Zink + Turnip + Adreno 735)'
    else
        echo 'CLASSIFICATION: C — Zink + Turnip + Adreno 735 identified'
    fi
else
    echo 'CLASSIFICATION: B — Zink or its Turnip/KGSL path is unresolved'
fi
echo "Evidence: $out"
