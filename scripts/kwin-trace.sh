#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
payload=$(base64 -w0 "$ROOT/diagnostics/crash-trace.c")
termux_sh "printf %s '$payload' | files/usr/bin/base64 -d > files/home/arch-rootfs/tmp/archdroid-crash-trace.c"
# Guest /tmp is bound to Termux tmp, so use /root for the build input.
termux_sh 'cp files/home/arch-rootfs/tmp/archdroid-crash-trace.c files/home/arch-rootfs/root/archdroid-crash-trace.c'
arch_exec 'set -e; aarch64-unknown-linux-gnu-gcc -fuse-ld=bfd -shared -fPIC -g -o /root/archdroid-crash-trace.so /root/archdroid-crash-trace.c; mkdir -p /tmp/archdroid-plasma; chmod 700 /tmp/archdroid-plasma; XDG_RUNTIME_DIR=/tmp/archdroid-plasma timeout 15 dbus-run-session -- env LD_PRELOAD=/root/archdroid-crash-trace.so kwin_wayland --virtual --no-lockscreen --no-kactivities'
