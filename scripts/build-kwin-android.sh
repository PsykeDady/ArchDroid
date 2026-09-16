#!/usr/bin/env bash
# Prepare and build the frozen Anland KWin port only in its private prefix.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
KWIN_VERSION=6.7.5
ANLAND_KWIN_COMMIT=beea4c3d22f08100b1b3acda1bd502e87bb1a347
WORK="${TMPDIR:-/tmp}/archdroid-kwin-${KWIN_VERSION}-anland-review"
PATCH_SOURCE="${ANLAND_KWIN_SOURCE:-${TMPDIR:-/tmp}/archdroid-kwin-anland}"
TARBALL="${TMPDIR:-/tmp}/kwin-${KWIN_VERSION}.tar.xz"
URL="https://download.kde.org/stable/plasma/${KWIN_VERSION}/kwin-${KWIN_VERSION}.tar.xz"
NO_DRM_PATCH="$ROOT/patches/kwin-6.7.5-anland/0001-anland-no-drm-6.7.5.patch"
INPUTMETHOD_PATCH="$ROOT/patches/kwin-6.7.5-anland/0002-anland-inputmethod-6.7.5.patch"
PREFIX=/root/.local/archdroid-kwin

test -d "$PATCH_SOURCE/.git" || { echo "set ANLAND_KWIN_SOURCE to a checkout at $ANLAND_KWIN_COMMIT" >&2; exit 2; }
test "$(git -C "$PATCH_SOURCE" rev-parse HEAD)" = "$ANLAND_KWIN_COMMIT" || { echo 'wrong Anland KWin revision' >&2; exit 2; }
test -f "$TARBALL" || curl -fL -o "$TARBALL" "$URL"
rm -rf "$WORK"; mkdir -p "$WORK"; tar -C "$WORK" --strip-components=1 -xf "$TARBALL"
patch --batch -d "$WORK" -p1 < "$PATCH_SOURCE/debian/patches/Add-support-for-Anland-display-daemon.patch" || true
if test -f "$WORK/src/inputmethod.cpp.rej"; then
  echo 'EXPECTED_GATE: optional input-method hunk needs a 6.7.5 port; backend sources were imported.'
fi
patch --batch -d "$WORK" -p1 < "$NO_DRM_PATCH"
patch --batch -d "$WORK" -p1 < "$INPUTMETHOD_PATCH"
echo "Prepared $WORK with the private no-DRM port."
if [[ ${ARCHDROID_KWIN_PREPARE_ONLY:-0} == 1 ]]; then
  exit 0
fi

source "$ROOT/scripts/termux-shell.sh"
ARCHIVE=/tmp/archdroid-kwin-6.7.5-anland.tar.gz
tar -C "$(dirname "$WORK")" -czf "$ARCHIVE" "$(basename "$WORK")"
adb push "$ARCHIVE" /data/local/tmp/archdroid-kwin-6.7.5-anland.tar.gz >/dev/null
termux_sh "set -eu; rm -rf files/home/arch-rootfs/root/.local/archdroid-kwin/src files/home/arch-rootfs/root/.local/archdroid-kwin/build; mkdir -p files/home/arch-rootfs/root/.local/archdroid-kwin; tar -C files/home/arch-rootfs/root/.local/archdroid-kwin -xzf /data/local/tmp/archdroid-kwin-6.7.5-anland.tar.gz; mv files/home/arch-rootfs/root/.local/archdroid-kwin/$(basename "$WORK") files/home/arch-rootfs/root/.local/archdroid-kwin/src"
arch_exec "cmake -S $PREFIX/src -B $PREFIX/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$PREFIX -DQt6WaylandGlobalPrivate_DIR=/usr/lib/cmake/Qt6WaylandGlobalPrivate -DQt6Svg_DIR=/usr/lib/cmake/Qt6Svg >$PREFIX/configure.log 2>&1"
arch_exec "ninja -C $PREFIX/build install >$PREFIX/build.log 2>&1"
echo "Installed private KWin under $PREFIX"
