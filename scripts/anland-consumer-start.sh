#!/usr/bin/env bash
# Install and start the isolated compatible consumer and Termux Binder bridge.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SOURCE="${ANLAND_CONSUMER_SOURCE:-${TMPDIR:-/tmp}/archdroid-anland-consumer-source}"
SOURCE_COMMIT=b8568c1a5e0f1de46db288b3e05a2aba26c6f8c8
APK="$ROOT/artifacts/anland-consumer/AnlandTermux-compatible-debug.apk"
LAUNCHER="$SOURCE/termux/anland/anland-compatible"
SOCKET=/data/data/com.termux/files/usr/tmp/anland-archdroid/display_daemon.sock
source "$ROOT/scripts/termux-shell.sh"

test -s "$APK" || { echo "Run scripts/build-anland-consumer.sh first" >&2; exit 1; }
test -f "$LAUNCHER" || { echo "Missing frozen Anland compatible launcher: $LAUNCHER" >&2; exit 1; }
test "$(git -C "$SOURCE" rev-parse HEAD)" = "$SOURCE_COMMIT" || { echo "Wrong Anland source revision" >&2; exit 1; }
termux_sh "test -S '$SOCKET'" || { echo "Start the isolated daemon first" >&2; exit 1; }
adb install -r "$APK"
adb push "$LAUNCHER" /data/local/tmp/anland-compatible >/dev/null
termux_sh "set -eu; install -Dm700 /data/local/tmp/anland-compatible files/usr/bin/anland-archdroid-compatible; if pidof anland-compatible >/dev/null 2>&1; then echo compatible-bridge-already-running; else nohup files/usr/bin/anland-archdroid-compatible '$SOCKET' > files/home/.anland-archdroid-compatible.log 2>&1 & echo \$!; fi"
adb shell am start -n com.anland.termux/.MainActivity
echo "Consumer and compatible bridge started for $SOCKET"
