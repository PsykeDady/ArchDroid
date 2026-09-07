#!/usr/bin/env bash
source "$(dirname "${BASH_SOURCE[0]}")/env.sh"
if [[ -n "${ANDROID_SERIAL:-}" ]]; then
    adb -s "$ANDROID_SERIAL" get-state >/dev/null
else
    mapfile -t devices < <(adb devices | awk 'NR>1 && $2=="device" {print $1}')
    if [[ ${#devices[@]} != 1 ]]; then
        echo 'Expected one authorized tablet; set ANDROID_SERIAL explicitly.' >&2
        exit 1
    fi
    export ANDROID_SERIAL="${devices[0]}"
fi
