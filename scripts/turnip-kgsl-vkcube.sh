#!/usr/bin/env bash
# One bounded Vulkan presentation probe using the private Turnip/KGSL ICD.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
MESA_VERSION=26.2.2
PREFIX=/root/.local/archdroid-gpu/mesa-${MESA_VERSION}-kgsl
out="$ROOT/artifacts/turnip-kgsl-vkcube/$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "$out"

set +e
arch_exec "set -eu; prefix='$PREFIX'; icd=\$(find \"\$prefix/share/vulkan/icd.d\" -name '*freedreno*.json' -type f | head -n 1); test -n \"\$icd\"; export DISPLAY=:1 XDG_RUNTIME_DIR=/tmp LD_LIBRARY_PATH=\"\$prefix/lib\" VK_DRIVER_FILES=\"\$icd\" VK_LOADER_DEBUG=driver,warn TU_DEBUG=startup; timeout 25 vkcube --wsi xcb --width 640 --height 480 --c 480" >"$out/vkcube.txt" 2>&1 &
pid=$!
sleep 3
adb exec-out screencap -p >"$out/screen.png" 2>"$out/screencap-error.txt"
wait "$pid"
rc=$?
set -e
printf 'vkcube exit=%s\n' "$rc" | tee "$out/status.txt"
if grep -Eqi 'Turnip Adreno.*735|Found compatible device' "$out/vkcube.txt" && [[ $rc -eq 0 ]]; then
    echo 'CLASSIFICATION: D — Vulkan hardware rendering completed; inspect screen.png for WSI evidence.'
else
    echo 'CLASSIFICATION: C — physical device works; X11 WSI/rendering probe did not complete.'
fi
echo "Evidence: $out"
exit "$rc"
