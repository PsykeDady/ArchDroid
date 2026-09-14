#!/usr/bin/env bash
# Isolated Turnip test: bind KGSL only, deliberately omit /dev/dri.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
trace=${ARCHDROID_TURNIP_STRACE:-0}
[[ $trace == 0 || $trace == 1 ]] || { echo 'ARCHDROID_TURNIP_STRACE must be 0 or 1' >&2; exit 2; }
termux_sh 'export ROOT=files/home/arch-rootfs P=/data/data/com.termux/files/usr/bin/proot
exec "$P" -0 -r "$ROOT" -b /dev/kgsl-3d0 -b /proc -b /sys -b files/usr/tmp:/tmp -w /root \
  /usr/bin/env -i PATH=/usr/bin:/usr/sbin:/bin:/sbin HOME=/root TERM=xterm TU_DEBUG=startup ARCHDROID_TURNIP_STRACE='"$trace"' \
  /bin/sh -c "ls -l /dev/kgsl-3d0 /dev/dri 2>&1 || true
    if [ \"\$ARCHDROID_TURNIP_STRACE\" = 1 ]; then
      strace -f -e trace=openat,ioctl -o /tmp/archdroid-turnip-kgsl.strace timeout 20 vulkaninfo --summary
      result=\$?
      echo \"-- KGSL trace --\"
      grep -E \"kgsl|dri|ioctl\" /tmp/archdroid-turnip-kgsl.strace || true
      exit \$result
    fi
    timeout 20 vulkaninfo --summary"'
