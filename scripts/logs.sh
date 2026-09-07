#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/device.sh"
adb logcat -d -v threadtime ArchDroid:I AndroidRuntime:E '*:S'
