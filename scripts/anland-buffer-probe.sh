#!/usr/bin/env bash
# Receive one Android buffer set in the Arch guest and inspect it read-only.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
SOCKET=${ANLAND_SOCKET:-/tmp/anland-archdroid/display_daemon.sock}
PRESENT_ENV=
if [[ ${ANLAND_BUFFER_PROBE_PRESENT:-0} == 1 ]]; then
    PRESENT_ENV='ANLAND_BUFFER_PROBE_PRESENT=1 '
fi
adb push "$ROOT/scripts/anland-buffer-probe.c" /data/local/tmp/anland-buffer-probe.c >/dev/null
termux_sh "set -eu; install -Dm644 /data/local/tmp/anland-buffer-probe.c files/home/arch-rootfs/root/.local/archdroid-kwin/anland-buffer-probe.c"
arch_exec "set -eu; cc -O2 -Wall -Wextra -Werror /root/.local/archdroid-kwin/anland-buffer-probe.c -o /root/.local/archdroid-kwin/anland-buffer-probe; ${PRESENT_ENV}timeout 10 /root/.local/archdroid-kwin/anland-buffer-probe '$SOCKET'"
