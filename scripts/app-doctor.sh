#!/usr/bin/env bash
# Probe the guest installed by the ArchDroid APK, independent of its UI.
# Works because debug builds are debuggable (run-as).
set -euo pipefail
source "$(dirname "$0")/device.sh"
pkg=it.archdroid.app
adb shell pm path "$pkg" >/dev/null || { echo "$pkg not installed" >&2; exit 1; }
lib=$(adb shell dumpsys package "$pkg" | sed -n 's/^ *legacyNativeLibraryDir=//p' | head -1 | tr -d '\r')/arm64
guest=${*:-'. /etc/os-release; echo "$PRETTY_NAME"; uname -srm; id; pacman -Dk; getent hosts archlinux.org; echo APP_DOCTOR_OK'}
encoded=$(printf '%s' "$guest" | base64 -w0)
adb shell "run-as $pkg sh -c '
set -e
cd files
test -f rootfs.installed || { echo ROOTFS NOT INSTALLED; exit 3; }
export LD_LIBRARY_PATH=\$PWD/host-lib:$lib PROOT_LOADER=$lib/libproot-loader.so PROOT_TMP_DIR=\$PWD/proot-tmp
exec $lib/libproot.so --kill-on-exit --link2symlink -0 -r \$PWD/rootfs -b /dev -b /proc -b /sys -w /root \
  /usr/bin/env -i HOME=/root PATH=/usr/local/sbin:/usr/local/bin:/usr/bin TERM=dumb LANG=C.UTF-8 \
  /bin/sh -c \"echo $encoded | base64 -d | /bin/sh\"
'"
