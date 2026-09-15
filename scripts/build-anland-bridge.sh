#!/usr/bin/env bash
# Build only the Bionic relay daemon from the Anland 5.13.3 source.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ANLAND_COMMIT=b8568c1a5e0f1de46db288b3e05a2aba26c6f8c8
SOURCE_URL=https://github.com/lfdevs/anland-termux.git
NDK="${ANDROID_NDK_HOME:-$ROOT/.toolchain/android-sdk/ndk/27.0.12077973}"
CLANG="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android30-clang"
WORK="${TMPDIR:-/tmp}/archdroid-anland-termux-${ANLAND_COMMIT}"
OUT="$ROOT/artifacts/anland-bridge"

test -x "$CLANG" || { echo "missing NDK compiler: $CLANG" >&2; exit 1; }
rm -rf "$WORK"
git clone --quiet "$SOURCE_URL" "$WORK"
test "$(git -C "$WORK" rev-parse HEAD)" = "$ANLAND_COMMIT" || git -C "$WORK" checkout --quiet --detach "$ANLAND_COMMIT"
test "$(git -C "$WORK" rev-parse HEAD)" = "$ANLAND_COMMIT"
mkdir -p "$OUT"
"$CLANG" -O2 -Wall -Wextra -Wpedantic -std=c11 \
  "$WORK/termux/anland/anland.c" "$WORK/termux/anland/common/socket_utils.c" \
  -o "$OUT/anland-daemon"
sha256sum "$OUT/anland-daemon" | tee "$OUT/anland-daemon.sha256"
printf 'source=%s\ncommit=%s\nndk=%s\n' "$SOURCE_URL" "$ANLAND_COMMIT" "$NDK" > "$OUT/build-info.txt"
echo "Built $OUT/anland-daemon"
