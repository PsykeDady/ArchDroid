#!/usr/bin/env bash
# Compile/run the generic producer probe inside the Arch glibc guest.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
# Termux's private $TMPDIR is bind-mounted as /tmp inside the Arch PRoot.
SOCKET=${ANLAND_SOCKET:-/tmp/anland-archdroid/display_daemon.sock}
adb push "$ROOT/scripts/anland-protocol-probe.c" /data/local/tmp/anland-protocol-probe.c >/dev/null
termux_sh "set -eu; install -Dm644 /data/local/tmp/anland-protocol-probe.c files/home/arch-rootfs/root/.local/archdroid-kwin/anland-protocol-probe.c"
arch_exec "set -eu; mkdir -p /root/.local/archdroid-kwin; cc -O2 -Wall -Wextra /root/.local/archdroid-kwin/anland-protocol-probe.c -o /root/.local/archdroid-kwin/anland-protocol-probe; timeout 5 /root/.local/archdroid-kwin/anland-protocol-probe '$SOCKET'"
