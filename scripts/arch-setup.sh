#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/device.sh"
source "$ROOT/scripts/termux-shell.sh"

readonly ROOTFS_URL="http://os.archlinuxarm.org/os/ArchLinuxARM-aarch64-latest.tar.gz"
readonly ROOTFS_MD5_URL="${ROOTFS_URL}.md5"
readonly ROOTFS_FILE="$ROOT/artifacts/rootfs/ArchLinuxARM-aarch64-latest.tar.gz"
readonly ROOTFS_MD5="$ROOT/artifacts/rootfs/ArchLinuxARM-aarch64-latest.tar.gz.md5"
mkdir -p "$ROOT/artifacts/rootfs"

if ! adb shell pm path com.termux >/dev/null 2>&1; then
    echo 'Termux is not installed. Install the official arm64 APK first.' >&2
    exit 1
fi

curl -fL --retry 3 -o "$ROOTFS_MD5" "$ROOTFS_MD5_URL"
curl -fL --retry 3 -C - -o "$ROOTFS_FILE" "$ROOTFS_URL"
(cd "$(dirname "$ROOTFS_FILE")" && md5sum -c "$(basename "$ROOTFS_MD5")")

adb push "$ROOTFS_FILE" /data/local/tmp/ArchLinuxARM-aarch64-latest.tar.gz >/dev/null
termux_sh 'rm -rf files/home/arch-rootfs; mkdir -p files/home/arch-rootfs; tar --no-same-owner --no-same-permissions -xzf /data/local/tmp/ArchLinuxARM-aarch64-latest.tar.gz -C files/home/arch-rootfs; rm -f /data/local/tmp/ArchLinuxARM-aarch64-latest.tar.gz'
termux_sh 'rm -f files/home/arch-rootfs/etc/resolv.conf; printf "nameserver 192.168.1.1\n" > files/home/arch-rootfs/etc/resolv.conf; sed -i "s/^#DisableSandboxFilesystem/DisableSandboxFilesystem/; s/^#DisableSandboxSyscalls/DisableSandboxSyscalls/" files/home/arch-rootfs/etc/pacman.conf; mkdir -p files/home/arch-rootfs/etc/pacman.d/gnupg; chmod 700 files/home/arch-rootfs/etc/pacman.d/gnupg'
arch_exec 'pacman-key --init >/dev/null 2>&1 || true; pacman-key --populate archlinux >/dev/null 2>&1 || true; pacman-key --lsign-key 77193F152BDBE6A6 >/dev/null 2>&1 || true; pacman -Dk'
termux_sh "printf 'url=%s\\nmd5=' '$ROOTFS_URL'; cat files/home/arch-rootfs/etc/resolv.conf" > "$ROOT/artifacts/rootfs/installed-metadata.txt"
echo "Arch rootfs installed under Termux private storage: $ARCH_TERMUX_ROOT"
