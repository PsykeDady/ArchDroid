#!/usr/bin/env bash
# Build the frozen upstream compatible Android display client in isolation.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SOURCE_URL=https://github.com/lfdevs/anland-termux.git
SOURCE_COMMIT=b8568c1a5e0f1de46db288b3e05a2aba26c6f8c8
SOURCE="${ANLAND_CONSUMER_SOURCE:-${TMPDIR:-/tmp}/archdroid-anland-consumer-source}"
SDK="$ROOT/.toolchain/android-sdk"
OUT="$ROOT/artifacts/anland-consumer"

if [[ ! -d "$SOURCE/.git" ]]; then
    git clone "$SOURCE_URL" "$SOURCE"
    git -C "$SOURCE" checkout --detach "$SOURCE_COMMIT"
fi
test "$(git -C "$SOURCE" rev-parse HEAD)" = "$SOURCE_COMMIT" || {
    echo "Wrong Anland source revision at $SOURCE" >&2
    exit 1
}
test -d "$SDK" || { echo "Missing Android SDK: $SDK" >&2; exit 1; }

ANDROID_HOME="$SDK" gradle --no-daemon --console=plain -p "$SOURCE/app" assembleCompatibleDebug

APK="$SOURCE/app/build/outputs/apk/compatible/debug/AnlandTermux-compatible-debug.apk"
test -s "$APK"
mkdir -p "$OUT"
cp "$APK" "$OUT/AnlandTermux-compatible-debug.apk"
sha256sum "$OUT/AnlandTermux-compatible-debug.apk"
echo "source=$SOURCE_URL commit=$SOURCE_COMMIT variant=compatibleDebug" > "$OUT/build-info.txt"
