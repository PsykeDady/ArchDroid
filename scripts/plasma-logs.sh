#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
output="$ROOT/artifacts/plasma/$(date -u +%Y%m%dT%H%M%SZ)"
mkdir -p "$output"
"$ROOT/scripts/plasma-doctor.sh" >"$output/doctor.txt" 2>&1 || true
for file in kwin.log konsole.log activities.log plasmashell.log protocols.txt support.txt health.log; do
    arch_exec "cat /tmp/archdroid-plasma/$file" >"$output/$file" 2>&1 || true
done
termux_sh 'cat files/home/.local/state/archdroid/plasma/session.log' >"$output/session.log" 2>&1 || true
adb shell dumpsys activity exit-info com.termux.x11 >"$output/android-exit-info.txt"
printf 'Logs saved: %s\n' "$output"
