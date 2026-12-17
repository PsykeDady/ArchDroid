#!/usr/bin/env bash
# Probe the guest installed by the ArchDroid APK, independent of its UI.
# Works because debug builds are debuggable (run-as).
# APP_DOCTOR_ROOT=0: fake uid 1000 instead of root (PRoot -i), e.g. for makepkg.
# APP_DOCTOR_BINDS: extra PRoot args evaluated in files/ (e.g. '-b \$PWD/x:/proc/cpuinfo').
# APP_DOCTOR_PRE: device-side sh run in files/ before PRoot (e.g. to generate bind sources).
set -euo pipefail
source "$(dirname "$0")/device.sh"
pkg=it.archdroid.app
adb shell pm path "$pkg" >/dev/null || { echo "$pkg not installed" >&2; exit 1; }
lib=$(adb shell dumpsys package "$pkg" | sed -n 's/^ *legacyNativeLibraryDir=//p' | head -1 | tr -d '\r')/arm64
guest=${*:-'. /etc/os-release; echo "$PRETTY_NAME"; uname -srm; id; pacman -Dk; getent hosts archlinux.org; echo APP_DOCTOR_OK'}
root_flag=-0 home=/root
[[ ${APP_DOCTOR_ROOT:-1} == 0 ]] && root_flag="-i 1000:1000" home=/tmp/archdroid-build
encoded=$(printf '%s' "$guest" | base64 -w0)
binds=${APP_DOCTOR_BINDS:-} pre=${APP_DOCTOR_PRE:-true}
adb shell "run-as $pkg sh -c '
set -e
# Same rootfs path as the app (getFilesDir): --link2symlink stores absolute paths.
cd /data/data/$pkg/files
test -f rootfs.installed || { echo ROOTFS NOT INSTALLED; exit 3; }
$pre
repo=; test -d plasma-repo && repo=\"-b \$PWD/plasma-repo:/mnt/plasma-repo\"
export LD_LIBRARY_PATH=\$PWD/host-lib:$lib PROOT_LOADER=$lib/libproot-loader.so PROOT_TMP_DIR=\$PWD/proot-tmp
exec $lib/libproot.so --kill-on-exit --link2symlink --sysvipc $root_flag -r \$PWD/rootfs -b /dev -b /proc -b /sys \$repo $binds -w / \
  /usr/bin/env -i HOME=$home PATH=/usr/local/sbin:/usr/local/bin:/usr/bin TERM=dumb LANG=C.UTF-8 \
  /bin/sh -c \"echo $encoded | base64 -d | /bin/sh\"
'"
