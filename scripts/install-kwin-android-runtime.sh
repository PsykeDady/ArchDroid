#!/usr/bin/env bash
# Install the already-built Anland KWin runtime without building docs, tests or
# optional helpers. It is safe to rerun and never touches the system KWin.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PREFIX=/root/.local/archdroid-kwin
BUILD="$PREFIX/build"
ADB_SCRIPT=/data/local/tmp/archdroid-install-kwin-runtime.cmake
TERMUX_SCRIPT=/data/data/com.termux/files/usr/tmp/archdroid-install-kwin-runtime.cmake

source "$ROOT/scripts/termux-shell.sh"

adb push "$ROOT/cmake/InstallKWinRuntime.cmake" "$ADB_SCRIPT" >/dev/null
termux_sh "set -eu; cp '$ADB_SCRIPT' '$TERMUX_SCRIPT'"
termux_sh "set -eu; test -f '$TERMUX_SCRIPT'; cp '$TERMUX_SCRIPT' files/home/arch-rootfs/root/.local/archdroid-kwin/InstallKWinRuntime.cmake"
arch_exec "cmake -DBUILD_DIR=$BUILD -DINSTALL_PREFIX=$PREFIX -P $PREFIX/InstallKWinRuntime.cmake"
echo "Installed minimal KWin runtime in $PREFIX"
