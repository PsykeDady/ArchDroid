#!/usr/bin/env bash
# Read-only GPU diagnostics: Android and guest are separate evidence sources.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
out="$ROOT/artifacts/gpu/$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "$out"
probe() {
    local name=$1 rc=0
    shift
    "$@" > "$out/$name.txt" 2>&1 || rc=$?
    printf '%s exit=%s\n' "$name" "$rc" | tee -a "$out/status.txt"
}
probe android-vulkan adb shell cmd gpu vkjson
probe guest-inventory arch_exec 'uname -m; pacman -Q mesa mesa-utils; command -v vulkaninfo || true; ls -l /usr/share/vulkan/icd.d 2>&1; ls -l /dev/kgsl-3d0 /dev/dri/* 2>&1'
probe glx-baseline arch_exec 'DISPLAY=:1 LIBGL_ALWAYS_SOFTWARE=true GALLIUM_DRIVER=llvmpipe timeout 20 glxinfo -B'
probe glx-default arch_exec 'DISPLAY=:1 timeout 20 glxinfo -B'
probe egl-baseline arch_exec 'DISPLAY=:1 LIBGL_ALWAYS_SOFTWARE=true GALLIUM_DRIVER=llvmpipe timeout 20 eglinfo -B'
probe guest-vulkan arch_exec 'if command -v vulkaninfo >/dev/null; then timeout 20 vulkaninfo --summary; else echo "UNAVAILABLE: vulkaninfo not installed"; exit 127; fi'
echo 'Guest OpenGL baseline:'
grep -E 'Accelerated:|OpenGL renderer string:' "$out/glx-baseline.txt" || true
if grep -q 'llvmpipe' "$out/glx-baseline.txt"; then
    echo 'CLASSIFICATION: SOFTWARE (llvmpipe)'
else
    echo 'CLASSIFICATION: UNRESOLVED — inspect raw probes'
fi
echo "Evidence: $out"
echo 'Android Vulkan enumeration does not certify guest hardware rendering.'
