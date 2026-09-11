#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/device.sh"

# Execute a command inside Termux's private UID. Encode the program before
# handing it to adb: adb shell performs its own argument parsing, while the
# commands below intentionally contain quotes, semicolons and redirections.
termux_sh() {
    local program="$1"
    local encoded
    encoded="$(printf '%s' "$program" | base64 -w0)"
    adb shell "run-as com.termux /system/bin/sh -c 'printf %s $encoded | /data/data/com.termux/files/usr/bin/base64 -d | /data/data/com.termux/files/usr/bin/bash'"
}

ARCH_ROOT_REL="files/home/arch-rootfs"
ARCH_TERMUX_ROOT="/data/data/com.termux/files/home/arch-rootfs"
ARCH_TERMUX_USR="/data/data/com.termux/files/usr"

arch_exec() {
    local command="$1"
    local quoted
    printf -v quoted '%q' "$command"
    termux_sh "export ROOT=$ARCH_ROOT_REL; export P=$ARCH_TERMUX_USR/bin/proot; exec \$P -0 -r \$ROOT -b /dev -b /proc -b /sys -b files/usr/tmp:/tmp -w /root /usr/bin/env -i PATH=/usr/bin:/usr/sbin:/bin:/sbin HOME=/root TERM=xterm /bin/sh -c $quoted"
}
