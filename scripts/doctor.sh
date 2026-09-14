#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/device.sh"
"$JAVA_HOME/bin/java" -version
for item in platforms/android-35/android.jar build-tools/35.0.0/aapt2 ndk/27.0.12077973/ndk-build cmake/3.22.1/bin/cmake; do
    test -f "$ANDROID_HOME/$item" || { echo "MISSING $item" >&2; exit 1; }
    echo "OK $item"
done
"$ANDROID_HOME/ndk/27.0.12077973/toolchains/llvm/prebuilt/linux-x86_64/bin/clang" --version
adb version
adb devices -l

if adb shell pm path com.termux >/dev/null 2>&1; then
    echo
    echo '== Linux userspace =='
    "$(cd "$(dirname "$0")" && pwd)/arch-doctor.sh"
else
    echo 'Linux userspace: SKIPPED (Termux not installed)'
fi

if adb shell pm path com.termux.x11 >/dev/null 2>&1; then
    echo
    "$(cd "$(dirname "$0")" && pwd)/display-doctor.sh"
else
    echo 'Termux:X11: MISSING'
fi

if adb shell run-as com.termux test -f files/home/arch-rootfs/usr/local/bin/archdroid-plasma-probe; then
    bash "$(dirname "$0")/plasma-doctor.sh" || echo 'Plasma: INACTIVE or DEGRADED (see probe output)'
fi
