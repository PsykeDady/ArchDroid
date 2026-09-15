#!/usr/bin/env bash
# Bounded visible OpenGL/EGL probe with private Zink + Turnip/KGSL.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
client="${1:-es2gears_x11}"
case "$client" in
  eglgears_x11|es2gears_x11|xeglgears) ;;
  *) echo "Usage: $0 [eglgears_x11|es2gears_x11|xeglgears]" >&2; exit 64 ;;
esac
out="$ROOT/artifacts/zink-eglgears/$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "$out"
set +e
EGL_PLATFORM=x11 "$ROOT/scripts/zink-run.sh" timeout 18 "$client" >"$out/client.txt" 2>&1 &
pid=$!
sleep 8
adb exec-out screencap -p >"$out/screen.png" 2>"$out/screencap-error.txt"
wait "$pid"
rc=$?
set -e
printf '%s exit=%s (timeout is expected for the animated probe)\n' "$client" "$rc" | tee "$out/status.txt"
echo "Evidence: $out"
