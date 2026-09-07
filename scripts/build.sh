#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/env.sh"
cd "$ARCHDROID_ROOT"
exec ./gradlew --console=plain :app:assembleDebug "$@"
