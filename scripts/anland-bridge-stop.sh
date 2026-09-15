#!/usr/bin/env bash
# Stop only the isolated experimental relay; Termux:X11 and baseline KWin remain untouched.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
termux_sh "pkill -f 'anland-archdroid-daemon' 2>/dev/null || true; rm -f files/usr/tmp/anland-archdroid/display_daemon.sock; echo anland-bridge-stopped"
