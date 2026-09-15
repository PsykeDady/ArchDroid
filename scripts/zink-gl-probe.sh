#!/usr/bin/env bash
# Compile and run the isolated Zink pbuffer rendering proof inside Arch.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
out="$ROOT/artifacts/zink-gl-probe/$(date -u +%Y%m%dT%H%M%SZ)-$$"
mkdir -p "$out"
source "$ROOT/scripts/termux-shell.sh"
adb push "$ROOT/scripts/zink-gl-probe.c" /data/local/tmp/zink-gl-probe.c >/dev/null
termux_sh 'mkdir -p files/home/arch-rootfs/root/.local/archdroid-gpu/bin; cat /data/local/tmp/zink-gl-probe.c > files/home/arch-rootfs/root/.local/archdroid-gpu/bin/zink-gl-probe.c'
arch_exec '
  set -eu
  cc -O2 -Wall -Wextra -o /root/.local/archdroid-gpu/bin/zink-gl-probe \
    /root/.local/archdroid-gpu/bin/zink-gl-probe.c -lEGL -lGLESv2
'
set +e
EGL_PLATFORM=surfaceless "$ROOT/scripts/zink-run.sh" /root/.local/archdroid-gpu/bin/zink-gl-probe \
  >"$out/probe.txt" 2>&1
rc=$?
set -e
printf 'zink-gl-probe exit=%s\n' "$rc" | tee "$out/status.txt"
cat "$out/probe.txt"
echo "Evidence: $out"
exit "$rc"
