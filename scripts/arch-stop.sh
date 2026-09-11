#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
termux_sh 'if test -s files/home/arch-runtime.pid; then pid=$(cat files/home/arch-runtime.pid); kill "$pid" 2>/dev/null || true; rm -f files/home/arch-runtime.pid; echo "stopped pid=$pid"; else echo inactive; fi'
