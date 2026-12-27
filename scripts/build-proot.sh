#!/usr/bin/env bash
# Build PRoot for the APK: Termux's 5.1.107.105 source + patches/proot, same options and
# libraries as Termux's package (fetch-proot.sh installs these and the unmodified loader).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
dest="$ROOT/app/src/main/jniLibs/arm64-v8a"
cache="$ROOT/.toolchain/downloads/proot"
version=5.1.107.105
sum=d41ccba799f2998b19f13b89cf1bcc756cdd1f264f8d74f41fbf6bcf77990971 # = termux-packages
NDK="${ANDROID_NDK_HOME:-$ROOT/.toolchain/android-sdk/ndk/29.0.14206865}"
bin="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin"
stamp="$ROOT/.toolchain/proot-build.stamp"
id="$version $(cat "$ROOT"/patches/proot/*.patch "$0" | sha256sum | cut -d' ' -f1)"
if [[ ${1:-} != --force && -s $stamp && -s $dest/libproot.so ]] &&
    [[ $(<"$stamp") == "$id $(sha256sum <"$dest/libproot.so" | cut -d' ' -f1)" ]]; then
    echo "PRoot with ArchDroid's patches present"; exit 0
fi
[[ -x $bin/clang ]] || { echo "Android NDK missing: $NDK" >&2; exit 1; }
mkdir -p "$cache"
zip="$cache/proot-$version.zip"
echo "$sum  $zip" | sha256sum -c --status 2>/dev/null ||
    curl -fL --retry 3 -o "$zip" "https://github.com/termux/proot/archive/v$version.zip"
echo "$sum  $zip" | sha256sum -c
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
unzip -q "$zip" -d "$work"
src="$work/proot-$version"
for p in "$ROOT"/patches/proot/*.patch; do patch -d "$src" -p1 --forward <"$p"; done
# Headers of the pinned Termux packages (fetch-proot.sh has verified them).
for deb in "$cache"/libtalloc_*.deb "$cache"/libandroid-shmem_*.deb; do
    (cd "$work" && ar x "$deb" && tar -xf data.tar.* && rm -f data.tar.* control.tar.* debian-binary)
done
usr="$work/data/data/com.termux/files/usr"
make -s -C "$src/src" -j"$(nproc)" GIT=false CC="$bin/aarch64-linux-android26-clang" \
    STRIP="$bin/llvm-strip" OBJCOPY="$bin/llvm-objcopy" OBJDUMP="$bin/llvm-objdump" \
    PROOT_WITH_LIBANDROID_SHMEM=true PROOT_UNBUNDLE_LOADER=/data/data/com.termux/files/usr/libexec/proot \
    CPPFLAGS="-D_FILE_OFFSET_BITS=64 -D_GNU_SOURCE -Wno-error=implicit-function-declaration -I. -I$src/src -I$usr/include -DARG_MAX=131072 -DVERSION=\\\"$version-archdroid\\\"" \
    LDFLAGS="-L$usr/lib -ltalloc -landroid-shmem -Wl,-z,noexecstack" proot
grep -q HAVE_SECCOMP_FILTER "$src/src/build.h" && grep -q HAVE_PROCESS_VM "$src/src/build.h" ||
    { echo "PRoot built without seccomp or process_vm" >&2; exit 1; }
"$bin/llvm-strip" --strip-unneeded "$src/src/proot"
install -m 755 "$src/src/proot" "$dest/libproot.so"
echo "$id $(sha256sum <"$dest/libproot.so" | cut -d' ' -f1)" >"$stamp"
"$bin/llvm-readelf" -d "$dest/libproot.so" | grep NEEDED
ls -l "$dest/libproot.so"
