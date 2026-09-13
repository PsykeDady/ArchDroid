#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
"$ROOT/scripts/arch-exec.sh" pacman -S --needed --noconfirm weston wayland-utils qt6-wayland qt6-tools
source "$ROOT/scripts/termux-shell.sh"
# PRoot extraction can fail to create hard links; copy package-declared
# aliases from the native Termux filesystem, preserving executable contents when Android denies link creation.
termux_sh 'set -e; cd files/home/arch-rootfs; for pair in "usr/lib/qt6/bin/qtdiag usr/lib/qt6/bin/qtdiag6" "usr/bin/libdeflate-gunzip usr/bin/libdeflate-gzip" "usr/lib/qt6/bin/androiddeployqt usr/lib/qt6/bin/androiddeployqt6" "usr/lib/qt6/bin/qmake usr/lib/qt6/bin/qmake6" "usr/lib/qt6/bin/qtpaths usr/lib/qt6/bin/qtpaths6" "usr/lib/qt6/bin/wasmdeployqt usr/lib/qt6/bin/wasmdeployqt6"; do set -- $pair; test -e "$2" || /system/bin/cp -p "$1" "$2"; done'
payload=$(base64 -w0 "$ROOT/tablet/arch-wayland")
termux_sh "set -e; printf %s '$payload' | files/usr/bin/base64 -d > files/usr/bin/arch-wayland; chmod 700 files/usr/bin/arch-wayland; for name in start stop status; do ln -sf arch-wayland files/usr/bin/arch-wayland-\$name; done"
