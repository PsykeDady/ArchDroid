#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/device.sh"
adb install -r "$ARCHDROID_ROOT/app/build/outputs/apk/debug/app-debug.apk"
