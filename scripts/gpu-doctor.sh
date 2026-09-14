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
probe android-gpu adb shell 'getenforce; getprop ro.board.platform; getprop ro.soc.model; getprop ro.hardware.vulkan; ls -l /dev/kgsl-3d0 /dev/dri/* 2>&1'
probe guest-inventory arch_exec 'uname -m; pacman -Q mesa mesa-utils vulkan-icd-loader vulkan-tools vulkan-freedreno 2>&1; printf "%s\n" "-- relevant environment --"; env | grep -E "^(LIBGL|MESA|GALLIUM|VK_|TU_|QT_)" || true; printf "%s\n" "-- nodes --"; ls -l /dev/kgsl-3d0 /dev/dri/* 2>&1; printf "%s\n" "-- DRI drivers --"; find /usr/lib/dri -maxdepth 1 -type f -printf "%f\n" 2>/dev/null | sort; printf "%s\n" "-- Vulkan ICD --"; find /usr/share/vulkan/icd.d -type f -maxdepth 1 -print -exec cat {} \; 2>&1'
probe kgsl-ioctl "$ROOT/scripts/kgsl-probe.sh"
probe glx-baseline arch_exec 'DISPLAY=:1 LIBGL_ALWAYS_SOFTWARE=true GALLIUM_DRIVER=llvmpipe timeout 20 glxinfo -B'
probe glx-default arch_exec 'DISPLAY=:1 timeout 20 glxinfo -B'
probe egl-baseline arch_exec 'DISPLAY=:1 XDG_RUNTIME_DIR=/tmp LIBGL_ALWAYS_SOFTWARE=true GALLIUM_DRIVER=llvmpipe timeout 20 eglinfo -B'
probe guest-vulkan arch_exec 'VK_LOADER_DEBUG=driver,warn TU_DEBUG=startup timeout 20 vulkaninfo --summary'
probe turnip-kgsl-only "$ROOT/scripts/turnip-kgsl-test.sh"
probe turnip-kgsl-trace env ARCHDROID_TURNIP_STRACE=1 "$ROOT/scripts/turnip-kgsl-test.sh"
probe kwin-support termux_sh 'cat files/usr/tmp/archdroid-plasma/support.txt'
echo 'Guest OpenGL baseline:'
grep -E 'Accelerated:|OpenGL renderer string:' "$out/glx-baseline.txt" || true
if grep -q 'llvmpipe' "$out/glx-baseline.txt"; then
    echo 'CLASSIFICATION: SOFTWARE (llvmpipe)'
else
    echo 'CLASSIFICATION: UNRESOLVED — inspect raw probes'
fi
if grep -q 'Physical Devices:' "$out/guest-vulkan.txt"; then
    echo 'Turnip Vulkan: physical device enumerated — inspect raw device identity'
else
    echo 'Turnip Vulkan: FAILED — no physical device enumerated'
fi
echo 'Zink: NOT ATTEMPTED (requires a verified Vulkan physical device)'
echo 'KWin GPU: NOT ATTEMPTED; inspect kwin-support.txt for the preserved software baseline'
echo "Evidence: $out"
echo 'Android Vulkan enumeration does not certify guest hardware rendering.'
