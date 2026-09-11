#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
echo '== ArchDroid Linux userspace =='
adb get-state
adb shell getprop ro.product.model
if ! adb shell pm path com.termux >/dev/null 2>&1; then echo 'Termux: MISSING'; exit 1; fi
echo 'Termux: INSTALLED'
termux_sh 'test -x files/usr/bin/proot && echo "PRoot: $(files/usr/bin/proot --version 2>&1 | tail -1)"; test -x files/home/arch-rootfs/bin/sh && echo "Rootfs: PRESENT private-storage"'
echo '-- runtime probe --'
arch_exec 'set -e; uname -a; cat /etc/os-release; uname -m; id; df -h / /tmp /dev; free -h'
echo '-- network/pacman --'
arch_exec 'set -e; getent hosts archlinux.org; curl -fsS --max-time 15 https://archlinux.org/robots.txt -o /tmp/archlinux-robots.txt; test -s /tmp/archlinux-robots.txt; echo "HTTPS bytes=$(wc -c < /tmp/archlinux-robots.txt)"; pacman -Dk; pacman -Q tree; tree --version'
echo '-- namespaces and devices --'
arch_exec 'printf "guest-pid1="; cat /proc/1/comm 2>/dev/null || true; printf "guest-mounts="; head -3 /proc/mounts 2>/dev/null || true'
termux_sh 'export R=files/home/arch-rootfs; printf "rootfs=/data/data/com.termux/files/home/arch-rootfs\\n"; ls -ld "$R/dev" "$R/proc" "$R/sys" "$R/tmp"; ls -l /dev/kgsl-3d0 /dev/dri/card0 /dev/dri/renderD128 2>&1 || true; ls -ld /sdcard /storage/emulated/0 2>&1 || true; cat /proc/1/cmdline 2>/dev/null | tr "\\000" " "; echo'
if termux_sh 'test -s files/home/arch-runtime.pid && kill -0 "$(cat files/home/arch-runtime.pid)" 2>/dev/null'; then echo 'Runtime: ACTIVE'; else echo 'Runtime: INACTIVE (on-demand exec still available)'; fi
echo 'GPU: devices enumerated only; no Turnip/Zink/VirGL configuration attempted'
termux_sh 'if test -x files/usr/bin/arch-status; then files/usr/bin/arch-status; else echo "LOCAL COMMANDS: MISSING (run scripts/arch-install-local.sh)"; exit 1; fi'
