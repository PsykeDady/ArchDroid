#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
PREFIX=/root/.local/archdroid-kwin
TERMUX_SOCKET=/data/data/com.termux/files/usr/tmp/anland-archdroid/display_daemon.sock
echo '== Baseline KWin =='
arch_exec 'command -v kwin_wayland; kwin_wayland --version'
echo '== Experimental KWin =='
arch_exec "test -x $PREFIX/bin/kwin_wayland && $PREFIX/bin/kwin_wayland --version || echo experimental-not-installed; test -d $PREFIX; grep -H 'ANLAND_NO_DRM_DEVICE' $PREFIX/src/src/backends/anland/anland_backend.cpp 2>/dev/null || true; find $PREFIX -iname '*anland*' -type f 2>/dev/null || true"
echo '== Bridge =='
termux_sh "test -x files/usr/bin/anland-archdroid-daemon && echo daemon-installed || echo daemon-missing; test -S '$TERMUX_SOCKET' && echo socket-present || echo socket-absent; /system/bin/pm path com.anland.termux >/dev/null 2>&1 && echo activity-package-present || echo activity-absent"
echo '== Recent bridge handshake =='
termux_sh "test -f files/home/.anland-archdroid-daemon.log && tail -20 files/home/.anland-archdroid-daemon.log || echo daemon-log-absent"
