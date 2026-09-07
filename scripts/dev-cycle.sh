#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/device.sh"
cd "$ARCHDROID_ROOT"
run_id="$(date -u +%Y%m%dT%H%M%SZ)-$$"
output="$ARCHDROID_ROOT/artifacts/$run_id"
mkdir -p "$output"
exec > >(tee "$output/cycle.log") 2>&1
printf 'RUN_ID=%s\nDEVICE=%s\n' "$run_id" "$ANDROID_SERIAL"
previous_log_level="$(adb shell getprop log.tag.ArchDroid | tr -d '\r')"
[[ "$previous_log_level" =~ ^[A-Za-z]*$ ]] || { echo 'Unexpected log level' >&2; exit 1; }
restore_log_level() {
    if [[ -z "$previous_log_level" ]]; then
        adb shell 'setprop log.tag.ArchDroid ""'
    else
        adb shell setprop log.tag.ArchDroid "$previous_log_level"
    fi
}
trap restore_log_level EXIT
adb shell setprop log.tag.ArchDroid I
./scripts/build.sh
cp app/build/outputs/apk/debug/app-debug.apk "$output/app-debug.apk"
sha256sum "$output/app-debug.apk" > "$output/apk.sha256"
"$ANDROID_HOME/build-tools/35.0.0/aapt" dump badging "$output/app-debug.apk" > "$output/apk-metadata.txt"
"$ANDROID_HOME/build-tools/35.0.0/apksigner" verify --verbose "$output/app-debug.apk" > "$output/apk-signature.txt"
./scripts/install.sh
./scripts/run.sh "$run_id"
ready=0
for attempt in {1..20}; do
    ./scripts/logs.sh > "$output/logcat.txt"
    if grep -F "READY run=$run_id " "$output/logcat.txt"; then ready=1; break; fi
    sleep 1
done
adb shell dumpsys package it.archdroid.diagnostics > "$output/package.txt"
adb shell run-as it.archdroid.diagnostics cat files/logs/android.log > "$output/android.log"
for attempt in {1..5}; do
    adb exec-out screencap -p > "$output/screen.png"
    if python3 -c 'import pathlib,sys; sys.exit(not pathlib.Path(sys.argv[1]).read_bytes().startswith(b"\x89PNG\r\n\x1a\n"))' "$output/screen.png"; then break; fi
    sleep 1
done
if [[ "$ready" != 1 ]]; then echo "FAIL: no READY for $run_id"; exit 1; fi
adb shell pidof it.archdroid.diagnostics > "$output/pid.txt"
python3 scripts/verify-cycle.py "$output" "$run_id"
printf 'PASS run=%s evidence=%s\n' "$run_id" "$output"
