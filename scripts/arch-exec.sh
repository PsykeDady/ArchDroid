#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
if (($# == 0)); then
    echo 'usage: arch-exec.sh COMMAND [ARG...]' >&2
    exit 2
fi
printf -v command '%q ' "$@"
arch_exec "$command"
