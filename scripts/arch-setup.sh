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

# A setup rerun must never erase an installed guest and its user data.
if termux_sh 'test -e files/home/arch-rootfs'; then
    echo 'Rootfs already exists; preserving it. Use arch-install-local.sh to update commands.'
    exit 0
fi

if ! adb shell pm path com.termux >/dev/null 2>&1; then
    echo 'Termux is not installed. Install the official arm64 APK first.' >&2
    exit 1
fi

curl -fL --retry 3 -o "$ROOTFS_MD5" "$ROOTFS_MD5_URL"
curl -fL --retry 3 -C - -o "$ROOTFS_FILE" "$ROOTFS_URL"
(cd "$(dirname "$ROOTFS_FILE")" && md5sum -c "$(basename "$ROOTFS_MD5")")

adb push "$ROOTFS_FILE" /data/local/tmp/ArchLinuxARM-aarch64-latest.tar.gz >/dev/null
termux_sh 'set -e; mkdir files/home/arch-rootfs; files/usr/bin/tar --no-same-owner --no-same-permissions -xzf /data/local/tmp/ArchLinuxARM-aarch64-latest.tar.gz -C files/home/arch-rootfs'
adb shell rm -f /data/local/tmp/ArchLinuxARM-aarch64-latest.tar.gz
termux_sh 'rm -f files/home/arch-rootfs/etc/resolv.conf; printf "nameserver 1.1.1.1\nnameserver 8.8.8.8\n" > files/home/arch-rootfs/etc/resolv.conf; sed -i "s/^#DisableSandboxFilesystem/DisableSandboxFilesystem/; s/^#DisableSandboxSyscalls/DisableSandboxSyscalls/" files/home/arch-rootfs/etc/pacman.conf; mkdir -p files/home/arch-rootfs/etc/pacman.d/gnupg; chmod 700 files/home/arch-rootfs/etc/pacman.d/gnupg'
arch_exec 'set -e; pacman-key --init; pacman-key --populate archlinuxarm; pacman -Dk'
{
    printf 'url=%s\nretrieved=%s\n' "$ROOTFS_URL" "$(date -u +%FT%TZ)"
    cat "$ROOTFS_MD5"
    sha256sum "$ROOTFS_FILE"
} > "$ROOT/artifacts/rootfs/installed-metadata.txt"
"$ROOT/scripts/arch-install-local.sh"
echo "Arch rootfs installed under Termux private storage: $ARCH_TERMUX_ROOT"
