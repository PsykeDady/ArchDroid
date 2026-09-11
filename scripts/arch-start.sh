#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
termux_sh 'if test -s files/home/arch-runtime.pid && kill -0 "$(cat files/home/arch-runtime.pid)" 2>/dev/null; then echo "already-active pid=$(cat files/home/arch-runtime.pid)"; exit 0; fi; rm -f files/home/arch-runtime.pid; nohup /data/data/com.termux/files/usr/bin/proot -0 -r files/home/arch-rootfs -b /dev -b /proc -b /sys -b files/usr/tmp:/tmp -w /root /usr/bin/env -i PATH=/usr/bin:/usr/sbin:/bin:/sbin HOME=/root TERM=xterm /bin/sh -c "while :; do sleep 3600; done" > files/home/arch-runtime.log 2>&1 < /dev/null & echo $! > files/home/arch-runtime.pid; echo "started pid=$(cat files/home/arch-runtime.pid)"'
