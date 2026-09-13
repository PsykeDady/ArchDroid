#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
payload=$(base64 -w0 "$ROOT/tablet/arch-runtime")
termux_sh "set -e; printf %s '$payload' | files/usr/bin/base64 -d > files/usr/bin/arch-runtime.new; files/usr/bin/bash -n files/usr/bin/arch-runtime.new; chmod 700 files/usr/bin/arch-runtime.new; mv files/usr/bin/arch-runtime.new files/usr/bin/arch-runtime; for name in arch-start arch-stop arch-status arch-doctor arch-self-test; do ln -sf arch-runtime files/usr/bin/\$name; done"
if [[ -f "$ROOT/tablet/arch-gui-runtime" ]]; then
    gui_payload=$(base64 -w0 "$ROOT/tablet/arch-gui-runtime")
    termux_sh "set -e; printf %s '$gui_payload' | files/usr/bin/base64 -d > files/usr/bin/arch-gui-runtime.new; files/usr/bin/bash -n files/usr/bin/arch-gui-runtime.new; chmod 700 files/usr/bin/arch-gui-runtime.new; mv files/usr/bin/arch-gui-runtime.new files/usr/bin/arch-gui-runtime; for name in arch-gui-start arch-gui-stop arch-gui-restart arch-gui-status arch-gui-doctor; do ln -sf arch-gui-runtime files/usr/bin/\$name; done"
fi
echo 'Installed local commands in Termux PATH. Open Termux and type arch-start.'
