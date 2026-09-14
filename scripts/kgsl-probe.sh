#!/usr/bin/env bash
# Build and run the read-only KGSL ioctl probe inside the Arch guest.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
payload=$(base64 -w0 "$ROOT/diagnostics/kgsl-probe.c")
termux_sh "printf %s '$payload' | files/usr/bin/base64 -d > files/home/arch-rootfs/root/archdroid-kgsl-probe.c"
arch_exec 'set -e; aarch64-unknown-linux-gnu-gcc -O2 -Wall -Wextra -o /root/archdroid-kgsl-probe /root/archdroid-kgsl-probe.c; /root/archdroid-kgsl-probe'
