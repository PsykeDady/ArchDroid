#!/usr/bin/env bash
# Fetch pinned Termux PRoot (Bionic aarch64) into the APK jniLibs.
# Files are renamed lib*.so so Android extracts them to nativeLibraryDir,
# the only app location where execve() is allowed for targetSdk >= 29.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
dest="$ROOT/app/src/main/jniLibs/arm64-v8a"
cache="$ROOT/.toolchain/downloads/proot"
base="https://packages.termux.dev/apt/termux-main"
packages=(
    "pool/main/p/proot/proot_5.1.107.105_aarch64.deb da329490a50b9708d3be17357013cb3cd1c20b84c1849b51d437cb19ea2b1439"
    "pool/main/libt/libtalloc/libtalloc_2.5.0_aarch64.deb 556591f43bb773ad8777e1a29522640866a55f95dab71914418b94a8c58ad5a7"
    "pool/main/liba/libandroid-shmem/libandroid-shmem_0.7_aarch64.deb 0da3a24d558b93c92bcf8d611e0826a99ff96e396b148e6cdf33b47c47c57ff6"
)
wanted=(libproot.so libproot-loader.so libtalloc.so libandroid-shmem.so)
if [[ ${1:-} != --force ]]; then
    missing=0
    for f in "${wanted[@]}"; do [[ -s $dest/$f ]] || missing=1; done
    ((missing)) || { echo "PRoot jniLibs present: $dest"; exit 0; }
fi
mkdir -p "$cache" "$dest"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
for entry in "${packages[@]}"; do
    read -r path sum <<<"$entry"
    file="$cache/$(basename "$path")"
    if [[ ! -f $file ]] || ! echo "$sum  $file" | sha256sum -c --status; then
        curl -fL --retry 3 -o "$file" "$base/$path"
    fi
    echo "$sum  $file" | sha256sum -c
    mkdir "$work/pkg"
    (cd "$work/pkg" && ar x "$file" && tar -xf data.tar.* -C "$work")
    rm -rf "$work/pkg"
done
usr="$work/data/data/com.termux/files/usr"
install -m 755 "$usr/bin/proot" "$dest/libproot.so"
install -m 755 "$usr/libexec/proot/loader" "$dest/libproot-loader.so"
install -m 755 "$(readlink -f "$usr/lib/libtalloc.so.2")" "$dest/libtalloc.so"
install -m 755 "$usr/lib/libandroid-shmem.so" "$dest/libandroid-shmem.so"
sha256sum "$dest"/*.so
