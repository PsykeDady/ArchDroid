#!/usr/bin/env bash
# Deploy and start the isolated Bionic Anland relay in Termux private storage.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
DAEMON="$ROOT/artifacts/anland-bridge/anland-daemon"
SOCKET=/data/data/com.termux/files/usr/tmp/anland-archdroid/display_daemon.sock
test -x "$DAEMON" || { echo "run scripts/build-anland-bridge.sh first" >&2; exit 1; }
adb push "$DAEMON" /data/local/tmp/anland-daemon >/dev/null
termux_sh "set -eu; install -Dm700 /data/local/tmp/anland-daemon files/usr/bin/anland-archdroid-daemon; mkdir -p files/usr/tmp/anland-archdroid; pkill -f 'anland-archdroid-daemon' 2>/dev/null || true; nohup files/usr/bin/anland-archdroid-daemon --socket '$SOCKET' >files/home/.anland-archdroid-daemon.log 2>&1 & echo \$!"
echo "ANLAND_SOCKET=$SOCKET"
