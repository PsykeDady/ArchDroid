#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/env.sh"
cd "$ARCHDROID_ROOT"
./scripts/fetch-proot.sh
./scripts/build-proot.sh
exec ./gradlew --console=plain :app:assembleDebug "$@"
