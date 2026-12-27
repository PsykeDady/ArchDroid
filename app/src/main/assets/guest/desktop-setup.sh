#!/bin/bash
# ArchDroid: install KDE Plasma into the PRoot guest from the official Arch Linux ARM
# repositories. Safe to rerun.
#
# Plasma/KWin >= 6.8 composites only through OpenGL on a "render device". Without a
# GPU it uses Mesa llvmpipe as a software device, which KWin enables only when
# /dev/udmabuf opens (root-only on Android): udmabuf-shim.so provides it in userspace.
# KWin runs nested (Wayland backend) in archdroid-display, which hands frames to the
# app. Both helpers are built here from the sources shipped in the APK.
set -euo pipefail
lib=/usr/local/lib/archdroid
conf=/etc/pacman.conf
# Builds before 2026-12 froze a local Plasma 6.7.5 snapshot as the only repository.
if grep -q '^\[archdroid-plasma\]' "$conf" && [[ -f $conf.archdroid-orig ]]; then
    echo "Restoring the official repositories (removing the old Plasma 6.7.5 snapshot)"
    cp -p "$conf.archdroid-orig" "$conf"
fi
wanted=(
    kwin plasma-workspace plasma-desktop kscreen powerdevil upower sudo pipewire pipewire-pulse wireplumber plasma-pa plasma-nm spectacle konsole breeze xkeyboard-config xorg-xwayland
    wayland-utils wayland-protocols ttf-dejavu noto-fonts gcc dolphin kate gst-plugin-pipewire curl inetutils
    vulkan-icd-loader vulkan-tools mesa-utils
    # Turnip (gpu-setup.sh) build dependencies
    meson ninja python-mako python-packaging python-yaml bison flex pkgconf glslang spirv-tools
    libdrm libxshmfence libxrandr xcb-util-keysyms
)
# -yy: the mirror redirector may hand out a stale database (downloads then fail with
# 404), so always refetch it. -u: the whole system moves together (no partial upgrades).
for attempt in 1 2 3; do
    if pacman -Syyu --needed --noconfirm "${wanted[@]}"; then
        break
    fi
    ((attempt == 3)) && { echo "ERROR: package installation failed"; exit 22; }
    echo "pacman failed, retrying in 15 s (attempt $attempt)"
    sleep 15
done
# The stock rootfs ships an empty machine-id (meant for first boot under systemd).
if ! grep -qE '^[0-9a-f]{32}$' /etc/machine-id 2>/dev/null; then
    rm -f /etc/machine-id
    dbus-uuidgen >/etc/machine-id
fi
# Users created from the app are in wheel: let them administer the system with sudo.
mkdir -p /etc/sudoers.d
echo '%wheel ALL=(ALL:ALL) ALL' >/etc/sudoers.d/10-archdroid-wheel
chmod 440 /etc/sudoers.d/10-archdroid-wheel
# PRoot does not emulate setgroups(): sudo must read the user's groups from /etc/group.
grep -q '^Set group_source' /etc/sudo.conf 2>/dev/null || echo 'Set group_source dynamic' >>/etc/sudo.conf
bash "$lib/build-native.sh"
# GPU (Vulkan on the Adreno, OpenGL through Zink): optional, the desktop works without it.
bash "$lib/gpu-setup.sh" || echo "WARNING: GPU driver not built (software rendering only), see the lines above"
pacman -Q kwin plasma-workspace plasma-desktop kscreen powerdevil sudo pipewire-pulse plasma-pa konsole qt6-base mesa
version=$(pacman -Q kwin | awk '{print $2}')
if [[ $(vercmp "$version" 6.8) -lt 0 ]]; then
    echo "ERROR: KWin $version is older than 6.8 (the software render device needs 6.8)"
    exit 21
fi
pacman -Dk
echo ARCHDROID_DESKTOP_OK
