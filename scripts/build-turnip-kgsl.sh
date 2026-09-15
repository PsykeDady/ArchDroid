#!/usr/bin/env bash
# Build a glibc Turnip/KGSL ICD privately inside the Arch PRoot guest.
# It never installs into /usr and never changes the system ICD selection.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/termux-shell.sh"
MESA_VERSION=26.2.2
MESA_SHA256=eeb29ca7e56cfaa8e8a79538dcf834e3b18e501c31bef5145e959ea437cc4216
PREFIX=/root/.local/archdroid-gpu/mesa-${MESA_VERSION}-kgsl
SOURCE_URL=https://archive.mesa3d.org/mesa-${MESA_VERSION}.tar.xz

if [[ ${ARCHDROID_TURNIP_INSTALL_BUILD_DEPS:-0} == 1 ]]; then
    arch_exec 'pacman -S --needed --noconfirm base-devel meson ninja python-mako python-packaging python-yaml vulkan-headers'
    # PRoot cannot always extract package hard links. These aliases have the
    # same package-declared digest as their source files, so ordinary copies
    # preserve the executable content needed by the build tools.
    arch_exec 'test -e /usr/bin/aclocal-1.18 || cp -p /usr/bin/aclocal /usr/bin/aclocal-1.18; test -e /usr/bin/automake-1.18 || cp -p /usr/bin/automake /usr/bin/automake-1.18; pacman -Qk automake'
fi

arch_exec "set -eu
prefix='$PREFIX'
work=\"\$prefix/work\"
archive=\"\$work/mesa-${MESA_VERSION}.tar.xz\"
source=\"\$work/mesa-${MESA_VERSION}\"
build=\"\$work/build\"
mkdir -p \"\$work\"
if [ ! -f \"\$archive\" ]; then curl -fL --retry 3 -o \"\$archive\" '$SOURCE_URL'; fi
printf '%s  %s\\n' '$MESA_SHA256' \"\$archive\" | sha256sum -c -
if [ ! -d \"\$source\" ]; then tar -C \"\$work\" -xf \"\$archive\"; fi
if [ ! -f \"\$build/build.ninja\" ] || [ ! -f \"\$build/.archdroid-zink\" ]; then
  if [ -f \"\$build/build.ninja\" ]; then wipe=--wipe; else wipe=; fi
  meson setup \"\$build\" \"\$source\" \$wipe --prefix=\"\$prefix\" --libdir=lib --buildtype=release \\
    -Dplatforms=x11 -Dgallium-drivers=zink -Dvulkan-drivers=freedreno \\
    -Dfreedreno-kmds=kgsl -Dllvm=disabled -Dshared-llvm=disabled \\
    -Dglvnd=disabled -Degl=enabled -Dglx=dri -Dopengl=true -Dgles1=disabled -Dgles2=enabled \\
    -Dgbm=disabled -Dbuild-tests=false
  touch \"\$build/.archdroid-zink\"
fi
ninja -C \"\$build\"
ninja -C \"\$build\" install
icd=\$(find \"\$prefix/share/vulkan/icd.d\" -name '*freedreno*.json' -type f | head -n 1)
test -n \"\$icd\"
printf 'PREFIX=%s\\nICD=%s\\n' \"\$prefix\" \"\$icd\"
cat \"\$icd\"
ldd \"\$prefix/lib/libvulkan_freedreno.so\""

echo "Turnip/KGSL build installed privately at $PREFIX"
