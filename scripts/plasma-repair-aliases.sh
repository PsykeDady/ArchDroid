#!/usr/bin/env bash
# Targets verified in the installed Arch ARM package archives (September 2026).
set -euo pipefail
source "$(dirname "$0")/termux-shell.sh"
termux_sh 'set -e; cd files/home/arch-rootfs
for pair in \
"usr/bin/core_perl/perlbug usr/bin/core_perl/perlthanks" \
"usr/share/man/man1/perlbug.1perl.gz usr/share/man/man1/perlthanks.1perl.gz" \
"usr/bin/aarch64-unknown-linux-gnu-c++ usr/bin/aarch64-unknown-linux-gnu-g++" \
"usr/bin/aarch64-unknown-linux-gnu-c++ usr/bin/c++" \
"usr/bin/aarch64-unknown-linux-gnu-c++ usr/bin/g++" \
"usr/bin/aarch64-unknown-linux-gnu-gcc usr/bin/gcc" \
"usr/bin/aarch64-unknown-linux-gnu-gcc-ar usr/bin/gcc-ar" \
"usr/bin/aarch64-unknown-linux-gnu-gcc-nm usr/bin/gcc-nm" \
"usr/bin/aarch64-unknown-linux-gnu-gcc-ranlib usr/bin/gcc-ranlib"; do
    set -- $pair; test -e "$2" || /system/bin/cp -p "$1" "$2"
done'
arch_exec 'set -e
version=$(aarch64-unknown-linux-gnu-gcc -dumpversion)
target=/usr/bin/aarch64-unknown-linux-gnu-gcc-$version
pacman -Qlq gcc | grep -Fx "$target" >/dev/null && { test -e "$target" || cp -p /usr/bin/aarch64-unknown-linux-gnu-gcc "$target"; }
# Only restore ld when its expected package checksum matches ld.bfd.
if test ! -e /usr/bin/ld; then
    expected=$(gzip -dc /var/lib/pacman/local/binutils-*/mtree | sed -n "s@^./usr/bin/ld .*sha256digest=\([^ ]*\).*@\1@p")
    actual=$(sha256sum /usr/bin/ld.bfd | cut -d " " -f1)
    test -n "$expected" && test "$expected" = "$actual"
    cp -p /usr/bin/ld.bfd /usr/bin/ld
fi
pacman -Qk perl gcc binutils'
