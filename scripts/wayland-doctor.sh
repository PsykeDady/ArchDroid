#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
termux_sh 'export PATH=/data/data/com.termux/files/usr/bin:/system/bin; arch-wayland-status'
arch_exec 'pacman -Q weston wayland-utils qt6-base qt6-wayland qt6-tools; tail -30 /tmp/archdroid-wayland/terminal.log; tail -30 /tmp/archdroid-wayland/qt.log'
