#!/usr/bin/env bash
# Exercise only the private Turnip/KGSL ICD. No Zink, GL or Plasma changes.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
MESA_VERSION=26.2.2
PREFIX=/root/.local/archdroid-gpu/mesa-${MESA_VERSION}-kgsl
out="$ROOT/artifacts/turnip-kgsl/$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "$out"

probe() {
    local name=$1 rc=0
    shift
    "$@" >"$out/$name.txt" 2>&1 || rc=$?
    printf '%s exit=%s\n' "$name" "$rc" | tee -a "$out/status.txt"
}

probe android-node adb shell 'getprop ro.board.platform; getprop ro.soc.model; getenforce; ls -l /dev/kgsl-3d0 /dev/dri/* 2>&1'
probe kgsl-probe "$ROOT/scripts/kgsl-probe.sh"
probe private-install arch_exec "set -eu; prefix='$PREFIX'; find \"\$prefix/lib\" \"\$prefix/share/vulkan/icd.d\" -maxdepth 2 \( -type f -o -type l \) | sort; find \"\$prefix/share/vulkan/icd.d\" -name '*freedreno*.json' -type f -exec sh -c 'echo --- \"\$1\"; cat \"\$1\"' sh {} \\;"
probe vulkan arch_exec "set -eu; prefix='$PREFIX'; icd=\$(find \"\$prefix/share/vulkan/icd.d\" -name '*freedreno*.json' -type f | head -n 1); test -n \"\$icd\"; export LD_LIBRARY_PATH=\"\$prefix/lib\" VK_DRIVER_FILES=\"\$icd\" VK_LOADER_DEBUG=driver,warn TU_DEBUG=startup; timeout 30 vulkaninfo --summary"
probe strace arch_exec "set -eu; prefix='$PREFIX'; icd=\$(find \"\$prefix/share/vulkan/icd.d\" -name '*freedreno*.json' -type f | head -n 1); export LD_LIBRARY_PATH=\"\$prefix/lib\" VK_DRIVER_FILES=\"\$icd\" VK_LOADER_DEBUG=driver,warn TU_DEBUG=startup; strace -f -e trace=openat,ioctl -o /tmp/archdroid-turnip-kgsl-private.strace timeout 30 vulkaninfo --summary; rc=\$?; grep -E 'kgsl|/dev/dri|ioctl' /tmp/archdroid-turnip-kgsl-private.strace || true; exit \$rc"
probe selinux adb shell 'logcat -d -b all -v brief | grep -Ei "avc:|denied|kgsl|freedreno|turnip" | tail -200 || true'

if grep -Eqi 'Adreno.*735|Qualcomm.*Adreno' "$out/vulkan.txt" && grep -q '/dev/kgsl-3d0' "$out/strace.txt"; then
    echo 'CLASSIFICATION: C — Turnip enumerates hardware through KGSL'
elif [[ ! -d "$PREFIX" ]]; then
    echo 'CLASSIFICATION: A — private glibc Turnip/KGSL build is absent'
elif grep -q '/dev/kgsl-3d0' "$out/strace.txt"; then
    echo 'CLASSIFICATION: B — private ICD reached KGSL but did not enumerate Adreno'
else
    echo 'CLASSIFICATION: B — private ICD did not reach a usable KGSL path'
fi
echo "Evidence: $out"
