#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
echo '== Arch runtime log =='
termux_sh 'cat files/home/arch-runtime.log 2>/dev/null || true'
echo '== Arch package logs =='
termux_sh 'for f in files/home/arch-*.log; do test -f "$f" && { echo "--- $f"; tail -80 "$f"; }; done'
echo '== Local sessions and manual test reports =='
termux_sh 'for f in files/home/.local/state/archdroid/session-*/events files/home/.local/state/archdroid/local-test-*.txt; do test ! -f "$f" || { echo "--- $f"; cat "$f"; }; done'
echo '== Termux:X11 logs =='
termux_sh 'for f in files/home/.local/state/archdroid/display/*.log files/usr/tmp/archdroid-renderer.txt; do test ! -f "$f" || { echo "--- $f"; tail -100 "$f"; }; done'
