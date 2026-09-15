#!/usr/bin/env bash
# Run exactly one guest command with the private Zink + Turnip/KGSL stack.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
PREFIX=/root/.local/archdroid-gpu/mesa-26.2.2-kgsl
[[ $# -gt 0 ]] || { echo "usage: $0 COMMAND [ARG...]" >&2; exit 2; }
printf -v command '%q ' "$@"

arch_exec "set -eu
prefix='$PREFIX'
icd=\$(find \"\$prefix/share/vulkan/icd.d\" -name '*freedreno*.json' -type f | head -n 1)
test -f \"\$prefix/lib/libEGL.so.1\" && test -n \"\$icd\"
export DISPLAY=:1 XDG_RUNTIME_DIR=/tmp LD_LIBRARY_PATH=\"\$prefix/lib\"
export LIBGL_DRIVERS_PATH=\"\$prefix/lib/dri\" VK_DRIVER_FILES=\"\$icd\"
export MESA_LOADER_DRIVER_OVERRIDE=zink GALLIUM_DRIVER=zink MESA_VK_WSI_DEBUG=sw
exec $command"
