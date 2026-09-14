#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
payload=$(base64 -w0 "$ROOT/diagnostics/udev-nested.c")
termux_sh "printf %s '$payload' | files/usr/bin/base64 -d > files/home/arch-rootfs/tmp/archdroid-udev-nested.c"
# Guest /tmp is bound to Termux tmp, so use /root for the build input.
termux_sh 'cp files/home/arch-rootfs/tmp/archdroid-udev-nested.c files/home/arch-rootfs/root/archdroid-udev-nested.c'
arch_exec 'set -e; aarch64-unknown-linux-gnu-gcc -fuse-ld=bfd -shared -fPIC -O2 -o /usr/local/lib/archdroid-udev-nested.so /root/archdroid-udev-nested.c -ldl'
