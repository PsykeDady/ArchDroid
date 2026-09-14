#!/usr/bin/env bash
# Rolling repository: refresh and upgrade coherently before adding Plasma.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$ROOT/artifacts/plasma"
set -o pipefail
"$ROOT/scripts/arch-exec.sh" pacman -Syu --needed --noconfirm kwin plasma-workspace plasma-desktop konsole gcc 2>&1 | tee "$ROOT/artifacts/plasma/setup-$(date -u +%Y%m%dT%H%M%SZ).log"
"$ROOT/scripts/arch-exec.sh" /bin/sh -ec 'pacman -Q kwin plasma-workspace plasma-desktop konsole; pacman -Dk; kwin_wayland --help' | tee "$ROOT/artifacts/plasma/installed.txt"
"$ROOT/scripts/plasma-repair-aliases.sh"
"$ROOT/scripts/kwin-compat-build.sh"
"$ROOT/scripts/plasma-install-local.sh"
