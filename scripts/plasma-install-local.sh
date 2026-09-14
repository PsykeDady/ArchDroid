#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
for name in arch-plasma plasma-session plasma-probe; do
    payload=$(base64 -w0 "$ROOT/tablet/$name")
    termux_sh "set -e; printf %s '$payload' | files/usr/bin/base64 -d > files/usr/bin/$name.new; files/usr/bin/bash -n files/usr/bin/$name.new; chmod 700 files/usr/bin/$name.new; mv files/usr/bin/$name.new files/usr/bin/$name"
done
termux_sh 'for name in arch-plasma-start arch-plasma-stop arch-plasma-status arch-kwin-start; do ln -sf arch-plasma files/usr/bin/$name; done; mkdir -p files/home/arch-rootfs/usr/local/bin; cp files/usr/bin/plasma-session files/home/arch-rootfs/usr/local/bin/archdroid-plasma-session'
termux_sh 'cp files/usr/bin/plasma-probe files/home/arch-rootfs/usr/local/bin/archdroid-plasma-probe'
