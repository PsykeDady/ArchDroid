#!/bin/bash
# ArchDroid: install the Plasma desktop into the PRoot guest. Safe to rerun.
#
# KWin >= 6.8 (current Arch Linux ARM) composites only through OpenGL on a
# DRM/dma-buf render device, which a non-rooted Android app cannot provide.
# The verified software path is KWin 6.7.5 (QPainter, nested in X11), so the
# desktop is installed from a frozen snapshot of signed Arch Linux ARM packages
# placed in app-private storage (preferred, see scripts/push-plasma-snapshot.sh):
#   /data/data/it.archdroid.app/files/plasma-repo          (= /mnt/plasma-repo)
# or, if readable by the app, in the shared folder:
#   /sdcard/Android/data/it.archdroid.app/files/plasma-repo  (= /mnt/android/plasma-repo)
set -euo pipefail
lib=/usr/local/lib/archdroid
conf=/etc/pacman.conf
shopt -s nullglob
repo=/mnt/plasma-repo
[[ -d $repo ]] || repo=/mnt/android/plasma-repo
packages=("$repo"/*.pkg.tar.xz "$repo"/*.pkg.tar.zst)
if ((${#packages[@]} == 0)); then
    echo "ERROR: snapshot repository missing: $repo"
    echo "Current Arch Linux ARM ships KWin >= 6.8, which cannot run without GPU buffers."
    echo "Copy the Plasma 6.7.5 package snapshot (*.pkg.tar.xz + *.sig) into that folder and retry."
    exit 20
fi
echo "Snapshot repository: ${#packages[@]} package files"
if [[ ! -s $repo/archdroid-plasma.db.tar.gz ]]; then
    echo "Indexing the snapshot (several minutes)..."
    rm -f "$repo"/archdroid-plasma.db* "$repo"/archdroid-plasma.files*
    # -p: keep the newest when the cache holds several versions of a package.
    repo-add -q -n -p "$repo/archdroid-plasma.db.tar.gz" "${packages[@]}"
fi
# Mixing the frozen snapshot with the rolling repositories would be a partial
# upgrade, so the snapshot becomes the only repository. Original kept alongside.
if ! grep -q '^\[archdroid-plasma\]' "$conf"; then
    cp -p "$conf" "$conf.archdroid-orig"
    awk '/^\[/ && $0 != "[options]" {exit} {print}' "$conf.archdroid-orig" >"$conf"
    cat >>"$conf" <<'CONF'
# ArchDroid: frozen Plasma 6.7.5 snapshot (see /usr/local/lib/archdroid/desktop-setup.sh).
# The rolling repositories are in pacman.conf.archdroid-orig; enabling them
# upgrades KWin to a version that cannot display anything on this device.
[archdroid-plasma]
SigLevel = Required DatabaseNever
Server = file:///mnt/plasma-repo
CONF
fi
sed -i "/^\[archdroid-plasma\]/,/^\[/ s|^Server = .*|Server = file://$repo|" "$conf"
wanted=(kwin plasma-workspace plasma-desktop konsole xkeyboard-config xorg-xdpyinfo wayland-utils ttf-dejavu gcc)
pacman -Syy
for optional in breeze dolphin kate noto-fonts gdb; do
    pacman -Si "$optional" >/dev/null 2>&1 && wanted+=("$optional")
done
pacman -Suu --needed --noconfirm "${wanted[@]}"
# Packages rebuilt by ArchDroid against the snapshot (unsigned, local build:
# packaging/*/PKGBUILD, scripts/build-kscreen.sh). Dependencies come from the snapshot.
extra=("$repo"/extra/*.pkg.tar.xz "$repo"/extra/*.pkg.tar.zst)
((${#extra[@]} == 0)) || pacman -U --needed --noconfirm "${extra[@]}"
# The stock rootfs ships an empty machine-id (meant for first boot under systemd).
if ! grep -qE '^[0-9a-f]{32}$' /etc/machine-id 2>/dev/null; then
    rm -f /etc/machine-id
    dbus-uuidgen >/etc/machine-id
fi
# Nested-KWin compatibility shim (udev monitor fallback, O_TMPFILE refusal).
gcc -shared -fPIC -O2 -o "$lib/udev-nested.so" "$lib/udev-nested.c" -ldl
pacman -Q kwin plasma-workspace plasma-desktop konsole qt6-base
case "$(pacman -Q kwin)" in "kwin 6.7."*) ;; *) echo "ERROR: unsupported KWin version"; exit 21 ;; esac
pacman -Dk
echo ARCHDROID_DESKTOP_OK
