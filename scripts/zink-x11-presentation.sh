#!/usr/bin/env bash
# Compile, run and capture a controlled EGL/X11 presentation probe.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
mode="${1:-zink}"
case "$mode" in zink|baseline) ;; *) echo "Usage: $0 [baseline|zink]" >&2; exit 64;; esac
out="$ROOT/artifacts/zink-x11-presentation/$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "$out"
source "$ROOT/scripts/termux-shell.sh"
adb push "$ROOT/scripts/zink-x11-present-probe.c" /data/local/tmp/zink-x11-present-probe.c >/dev/null
termux_sh 'mkdir -p files/home/arch-rootfs/root/.local/archdroid-gpu/bin; cat /data/local/tmp/zink-x11-present-probe.c > files/home/arch-rootfs/root/.local/archdroid-gpu/bin/zink-x11-present-probe.c'
arch_exec 'cc -O2 -Wall -Wextra -o /root/.local/archdroid-gpu/bin/zink-x11-present-probe /root/.local/archdroid-gpu/bin/zink-x11-present-probe.c -lEGL -lGLESv2 -lX11'
set +e
if [[ "$mode" == zink ]]; then
  EGL_PLATFORM=x11 "$ROOT/scripts/zink-run.sh" /bin/sh -c 'strace -f -e trace=openat,ioctl,sendmsg,recvmsg -o /tmp/zink-x11-present.strace /root/.local/archdroid-gpu/bin/zink-x11-present-probe' >"$out/probe.txt" 2>&1 &
else
  "$ROOT/scripts/arch-exec.sh" /bin/sh -c 'DISPLAY=:1 /root/.local/archdroid-gpu/bin/zink-x11-present-probe' >"$out/probe.txt" 2>&1 &
fi
pid=$!
sleep 6
adb exec-out screencap -p >"$out/screen.png" 2>"$out/screencap-error.txt"
wait "$pid"; rc=$?
set -e
if [[ "$mode" == zink ]]; then termux_sh 'cat files/usr/tmp/zink-x11-present.strace 2>/dev/null || true' >"$out/strace.txt" || true; fi
printf 'mode=%s\n' "$mode" >"$out/mode.txt"
printf 'exit=%s\n' "$rc" | tee "$out/status.txt"
echo "Evidence: $out"
exit "$rc"
