#!/usr/bin/env bash
# Prepare, but never install, the frozen Anland KWin port for compatibility review.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
KWIN_VERSION=6.7.5
ANLAND_KWIN_COMMIT=beea4c3d22f08100b1b3acda1bd502e87bb1a347
WORK="${TMPDIR:-/tmp}/archdroid-kwin-${KWIN_VERSION}-anland-review"
PATCH_SOURCE="${ANLAND_KWIN_SOURCE:-${TMPDIR:-/tmp}/archdroid-kwin-anland}"
TARBALL="${TMPDIR:-/tmp}/kwin-${KWIN_VERSION}.tar.xz"
URL="https://download.kde.org/stable/plasma/${KWIN_VERSION}/kwin-${KWIN_VERSION}.tar.xz"

test -d "$PATCH_SOURCE/.git" || { echo "set ANLAND_KWIN_SOURCE to a checkout at $ANLAND_KWIN_COMMIT" >&2; exit 2; }
test "$(git -C "$PATCH_SOURCE" rev-parse HEAD)" = "$ANLAND_KWIN_COMMIT" || { echo 'wrong Anland KWin revision' >&2; exit 2; }
test -f "$TARBALL" || curl -fL -o "$TARBALL" "$URL"
rm -rf "$WORK"; mkdir -p "$WORK"; tar -C "$WORK" --strip-components=1 -xf "$TARBALL"
patch --batch -d "$WORK" -p1 < "$PATCH_SOURCE/debian/patches/Add-support-for-Anland-display-daemon.patch" || true
if test -f "$WORK/src/inputmethod.cpp.rej"; then
  echo 'EXPECTED_GATE: optional input-method hunk needs a 6.7.5 port; backend sources were imported.'
fi
if ! patch --dry-run -d "$WORK" -p1 < "$PATCH_SOURCE/debian/patches/backends-anland-Add-support-for-running-without-a-DR.patch"; then
  echo 'REQUIRED_GATE: no-DRM patch targets pre-6.7 paths and must be ported before a private KWin build.' >&2
  exit 3
fi
echo 'Unexpected: review patchset applied; add an explicit private-prefix build recipe before execution.'
