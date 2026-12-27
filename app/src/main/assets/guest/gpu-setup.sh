#!/bin/bash
# ArchDroid: Vulkan driver for the Adreno GPU (Turnip, Mesa), built on the device.
#
# Android exposes the GPU as /dev/kgsl-3d0 (Qualcomm KGSL), usable by any app. The official
# vulkan-freedreno package talks only to the Linux msm driver (/dev/dri), absent here, so
# Turnip is built from the official Mesa release with the KGSL backend and installed in
# /usr/local, next to the untouched system Mesa. OpenGL then runs on it through the system
# Mesa's Zink (GALLIUM_DRIVER=zink). Called by desktop-setup.sh; a failure is not fatal.
set -euo pipefail
version=26.3.2
sha256=a517285df253e605b5f5cb3ed600c2b2d44540e32ce46aa118d244bec89b103d # = Arch's mesa PKGBUILD
build=$version-2 # raise when the patch below changes
stamp=/usr/local/lib/archdroid/turnip-kgsl.version
lib=/usr/local/lib/libvulkan_freedreno.so

if [[ ! -e /dev/kgsl-3d0 ]]; then
    echo "GPU: no /dev/kgsl-3d0 (not a Qualcomm Adreno device), skipping Turnip"
    exit 0
fi
if [[ -f $stamp && $(<"$stamp") == "$build" && -f $lib ]]; then
    echo "GPU: Turnip $version (KGSL) already installed"
    exit 0
fi
work=/var/tmp/archdroid-mesa
rm -rf "$work"
mkdir -p "$work"
trap 'rm -rf "$work"' EXIT
echo "GPU: downloading Mesa $version from archive.mesa3d.org"
for attempt in 1 2 3; do
    curl -fL --retry 3 -o "$work/mesa.tar.xz" "https://archive.mesa3d.org/mesa-$version.tar.xz" && break
    ((attempt == 3)) && { echo "GPU: download failed"; exit 1; }
    sleep 10
done
echo "$sha256  $work/mesa.tar.xz" | sha256sum -c -
tar -xf "$work/mesa.tar.xz" -C "$work"
cd "$work/mesa-$version"
# Mesa offers VK_KHR_present_wait to X11 programs but never reports a frame as shown when it copies
# frames through memory (MESA_VK_WSI_DEBUG=sw, see archdroid-env.sh). DXVK then waits forever and
# Windows games freeze after a few frames. Report the frame once it has been sent.
python3 - src/vulkan/wsi/wsi_common_x11.c <<'PATCH'
import sys
path = sys.argv[1]
text = open(path).read()
old = """      result = x11_present_to_x11_sw(chain, image_index);
"""
new = """   {
      result = x11_present_to_x11_sw(chain, image_index);
      uint64_t shown = chain->images[image_index].present_id;
      if (result >= 0 && shown) {
         mtx_lock(&chain->present_progress_mutex);
         if (shown > chain->present_id) {
            chain->present_id = shown;
            u_cnd_monotonic_broadcast(&chain->present_progress_cond);
         }
         mtx_unlock(&chain->present_progress_mutex);
      }
   }
"""
if text.count(old) != 1:
    sys.exit("GPU: the present_wait patch does not fit this Mesa version")
open(path, "w").write(text.replace(old, new))
PATCH
echo "GPU: building Turnip with the KGSL backend (a few minutes)"
meson setup build --prefix=/usr/local --libdir=lib --buildtype=release -Db_ndebug=true \
    -Dvulkan-drivers=freedreno -Dfreedreno-kmds=kgsl -Dgallium-drivers= -Dplatforms=x11,wayland \
    -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=disabled -Dvideo-codecs= \
    -Dbuild-tests=false -Dvulkan-layers= -Dtools= >"$work/setup.log" 2>&1 || { tail -30 "$work/setup.log"; exit 1; }
ninja -C build -j"$(nproc)" >"$work/build.log" 2>&1 || { tail -30 "$work/build.log"; exit 1; }
ninja -C build install >"$work/install.log" 2>&1 || { tail -30 "$work/install.log"; exit 1; }
echo "$build" >"$stamp"
echo "GPU: Turnip $version installed"
vulkaninfo --summary 2>/dev/null | grep -E "deviceName|driverName" || true
