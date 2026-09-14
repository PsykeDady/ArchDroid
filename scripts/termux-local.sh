#!/usr/bin/env bash
# Request execution by TermuxService, so children inherit the real app domain.
set -euo pipefail
source "$(dirname "$0")/termux-shell.sh"
case "${1:-}" in
arch-gui-start|arch-gui-stop|arch-wayland-start|arch-wayland-stop|arch-plasma-start|arch-plasma-stop|arch-kwin-start|arch-plasma-status|arch-local-context) command=$1 ;;
*) echo 'Expected an approved ArchDroid local controller' >&2; exit 2 ;;
esac
termux_sh "export PATH=/data/data/com.termux/files/usr/bin:/system/bin; am startservice --user 0 -n com.termux/com.termux.app.RunCommandService -a com.termux.RUN_COMMAND --es com.termux.RUN_COMMAND_PATH /data/data/com.termux/files/usr/bin/$command --es com.termux.RUN_COMMAND_WORKDIR /data/data/com.termux/files/home --ez com.termux.RUN_COMMAND_BACKGROUND true"
