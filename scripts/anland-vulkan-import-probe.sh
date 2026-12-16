#!/usr/bin/env bash
# Build/run the isolated Turnip test against one Android buffer set.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
SOCKET=${ANLAND_SOCKET:-/tmp/anland-archdroid/display_daemon.sock}
PREFIX=/root/.local/archdroid-gpu/mesa-26.2.2-kgsl
adb push "$ROOT/scripts/anland-vulkan-import-probe.c" /data/local/tmp/anland-vulkan-import-probe.c >/dev/null
termux_sh "set -eu; install -Dm644 /data/local/tmp/anland-vulkan-import-probe.c files/home/arch-rootfs/root/.local/archdroid-kwin/anland-vulkan-import-probe.c"
arch_exec "set -eu; prefix='$PREFIX'; icd=\$(find \"\$prefix/share/vulkan/icd.d\" -name '*freedreno*.json' -type f | head -n 1); test -n \"\$icd\"; cc -O2 -Wall -Wextra -Werror /root/.local/archdroid-kwin/anland-vulkan-import-probe.c -lvulkan -o /root/.local/archdroid-kwin/anland-vulkan-import-probe; export LD_LIBRARY_PATH=\"\$prefix/lib\" VK_DRIVER_FILES=\"\$icd\" XDG_RUNTIME_DIR=/tmp; timeout 15 /root/.local/archdroid-kwin/anland-vulkan-import-probe '$SOCKET'"
