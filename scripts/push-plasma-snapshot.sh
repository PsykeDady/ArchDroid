#!/usr/bin/env bash
# Copy the frozen Plasma 6.7.5 package snapshot into ArchDroid's private storage
# (files/plasma-repo, bound in the guest as /mnt/plasma-repo).
#
# Source: the pacman cache of the verified Termux baseline guest (read-only use),
#   com.termux:files/home/arch-rootfs/var/cache/pacman/pkg
# or a host directory of *.pkg.tar.* + *.sig given as $1.
# Files pushed with plain `adb push` into /sdcard/Android/data/<pkg> end up owned by
# the shell user with mode 0600 and are unreadable by the app; run-as avoids that.
set -euo pipefail
source "$(dirname "$0")/device.sh"
pkg=it.archdroid.app
adb shell pm path "$pkg" >/dev/null || { echo "$pkg not installed" >&2; exit 1; }
adb shell "run-as $pkg mkdir -p files/plasma-repo"
if [[ $# -ge 1 ]]; then
    src=$1
    [[ -d $src ]] || { echo "not a directory: $src" >&2; exit 1; }
    tar -cf - -C "$src" --exclude='*.part' . | adb exec-in "run-as $pkg tar -xf - -C files/plasma-repo"
else
    cache=files/home/arch-rootfs/var/cache/pacman/pkg
    tar=/data/data/com.termux/files/usr/bin/tar
    adb shell "run-as com.termux sh -c 'cd $cache && $tar -cf - --exclude=\"*.part\" .' | run-as $pkg tar -xf - -C files/plasma-repo"
fi
# ArchDroid rebuilds (kscreen, scripts/build-kscreen.sh) → files/plasma-repo/extra.
extra=$(cd "$(dirname "$0")/.." && pwd)/artifacts/plasma-extra
if compgen -G "$extra/*.pkg.tar.*" >/dev/null; then
    adb shell "run-as $pkg mkdir -p files/plasma-repo/extra"
    tar -cf - -C "$extra" . | adb exec-in "run-as $pkg tar -xf - -C files/plasma-repo/extra"
    echo "extra packages: $(ls "$extra")"
fi
adb shell "run-as $pkg sh -c 'ls files/plasma-repo | grep -v sig\$ | grep -c pkg.tar; ls files/plasma-repo | grep \"^kwin-6\"; du -sm files/plasma-repo'"
echo "Then start the app (or rerun its installer) to install the desktop."
