#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
TERMUX_SOCKET=/data/data/com.termux/files/usr/tmp/anland-archdroid/display_daemon.sock
ARCH_SOCKET=/tmp/anland-archdroid/display_daemon.sock
echo '== Android / Termux bridge =='
adb get-state
adb shell 'getprop ro.product.cpu.abi; getenforce'
echo '== Bionic relay =='
termux_sh "test -x files/usr/bin/anland-archdroid-daemon && echo daemon-installed || echo daemon-missing; test -S '$TERMUX_SOCKET' && echo socket-listening || echo socket-missing; pgrep -af anland-archdroid-daemon || true; tail -40 files/home/.anland-archdroid-daemon.log 2>/dev/null || true"
echo '== Arch producer probe =='
if termux_sh "test -S '$TERMUX_SOCKET'" >/dev/null 2>&1; then
  ANLAND_SOCKET="$ARCH_SOCKET" "$ROOT/scripts/anland-protocol-probe.sh" || true
else
  echo 'SKIP: daemon socket inactive'
fi
echo '== Baseline guard =='
"$ROOT/scripts/plasma-doctor.sh"
