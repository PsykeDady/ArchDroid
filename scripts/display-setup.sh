#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
asset_dir="$ROOT/artifacts/termux-x11"
apk="$asset_dir/termux-x11-universal-sharedUid-debug.apk"
deb="$asset_dir/termux-x11-nightly-1.03.01-0-all.deb"
mkdir -p "$asset_dir"
download() { test -f "$2" || curl -fL --retry 3 -o "$2" "$1"; }
download 'https://github.com/termux/termux-x11/releases/download/nightly/termux-x11-universal-sharedUid-debug.apk' "$apk"
download 'https://github.com/termux/termux-x11/releases/download/nightly/termux-x11-nightly-1.03.01-0-all.deb' "$deb"
printf '%s  %s\n' b4a45aeabfe3ca5fc9801f3f5aaeee193bd0d52c508a81497f8d0c496844db9b "$apk" 953b68e62b51c46f7f48e2816da04e6afa5ddfe72da3de4ae59c7dd2bb65e868 "$deb" | sha256sum -c -
adb install -r --no-streaming "$apk"
adb push "$deb" /data/local/tmp/termux-x11.deb >/dev/null
termux_sh 'set -e; export PATH=/data/data/com.termux/files/usr/bin:/system/bin; apt-get update; DEBIAN_FRONTEND=noninteractive apt-get install -y x11-repo; apt-get update; DEBIAN_FRONTEND=noninteractive apt-get install -y xkeyboard-config; apt-get install -y /data/local/tmp/termux-x11.deb; dpkg-query -W x11-repo termux-x11-nightly xkeyboard-config'
adb shell rm -f /data/local/tmp/termux-x11.deb
arch_exec 'set -e; pacman -S --needed --noconfirm xorg-xclock xorg-xeyes xorg-xdpyinfo xorg-xev xorg-xwininfo xorg-fonts-misc ttf-dejavu xterm mesa-utils'
"$ROOT/scripts/arch-install-local.sh"
echo 'Termux:X11 and minimal Arch X11 clients installed.'
