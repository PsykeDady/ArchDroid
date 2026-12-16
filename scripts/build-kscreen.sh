#!/usr/bin/env bash
# Build kscreen 6.7.5 (display KCM, missing from the frozen Plasma snapshot) on the
# tablet, inside the ArchDroid guest, against the installed snapshot packages.
# Output: artifacts/plasma-extra/kscreen-*.pkg.tar.xz on the host and
# files/plasma-repo/extra/ in the app (installed by desktop-setup.sh with pacman -U).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(dirname "$here")
source "$here/device.sh"
pkg=it.archdroid.app
build=/tmp/archdroid-build/kscreen
out=$root/artifacts/plasma-extra
mkdir -p "$out"

echo "== build dependencies (snapshot repo, as root)"
bash "$here/app-doctor.sh" "set -e
pacman -S --needed --asdeps --noconfirm extra-cmake-modules wayland-protocols cmake make pkgconf fakeroot
rm -rf $build && mkdir -p $build && chmod -R 777 /tmp/archdroid-build"
base64 -w0 "$root/packaging/kscreen/PKGBUILD" | adb exec-in "run-as $pkg sh -c 'base64 -d > files/rootfs$build/PKGBUILD'"

echo "== makepkg (as the app uid; makepkg refuses root)"
APP_DOCTOR_ROOT=0 bash "$here/app-doctor.sh" "set -eo pipefail; cd $build && MAKEFLAGS=-j\$(nproc) makepkg -f --skippgpcheck --noconfirm 2>&1 | tail -40; ls -l $build/*.pkg.tar.*"

file=$(adb shell "run-as $pkg sh -c 'cd files/rootfs$build && ls kscreen-*.pkg.tar.*'" | tr -d '\r' | head -1)
[[ -n $file ]] || { echo "build produced no package" >&2; exit 1; }
adb shell "run-as $pkg sh -c 'mkdir -p files/plasma-repo/extra && rm -f files/plasma-repo/extra/kscreen-* && cp files/rootfs$build/$file files/plasma-repo/extra/'"
adb exec-out "run-as $pkg cat files/rootfs$build/$file" >"$out/$file"
sha256sum "$out/$file"
echo "KSCREEN_BUILD_OK $file"
