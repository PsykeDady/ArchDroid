#!/bin/bash
# ArchDroid optional component: box64, runs x86-64 (and, through Box32, i386) Linux programs.
#
# Not in the Arch Linux ARM repositories: built here from a pinned commit of box64_ARMistizio, the
# operator's fork of ptitSeb's box64 with the changes x86-64 programs needed on this tablet
# (its MEMORY.md lists them). A new "version" makes the app offer the update (ArchRuntime).
# Android offers no binfmt_misc without root, so programs start as "box64 PROGRAM" or from
# Dolphin with "Open with > box64". Run by the app as root; safe to rerun.
set -euo pipefail
version=0.4.5-armistizio-f0832e6
commit=f0832e6db05d2d13d59ffbf0242c1c8716bd1d38
sha256=43e745bc54a83f3db2f243755cba61e47c1ebe78af2d0d234a643cbc5de6358f
stamp=/usr/local/lib/archdroid/extras/box64
if [[ -f $stamp && $(<"$stamp") == "$version" && -x /usr/local/bin/box64 ]]; then
    echo "box64 $version already installed"
    exit 0
fi
# -u: no partial upgrades (the new packages may need newer libraries). An update of box64 alone
# finds the tools already there and leaves the system as it is.
tools=(gcc cmake ninja python curl)
pacman -Q "${tools[@]}" >/dev/null 2>&1 || pacman -Syu --needed --noconfirm "${tools[@]}"
work=/var/tmp/archdroid-box64
rm -rf "$work"
mkdir -p "$work"
trap 'rm -rf "$work"' EXIT
echo "box64: downloading $version"
curl -fL --retry 5 --retry-delay 5 --connect-timeout 30 -o "$work/box64.tar.gz" \
    "https://github.com/PsykeDady/box64_ARMistizio/archive/$commit.tar.gz"
echo "$sha256  $work/box64.tar.gz" | sha256sum -c -
tar -xzf "$work/box64.tar.gz" -C "$work"
cd "$work/box64_ARMistizio-$commit"
# BAD_SIGNAL: Android kernels report some faults without the details box64 expects.
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_INSTALL_PREFIX=/usr/local \
    -DARM_DYNAREC=ON -DBOX32=ON -DBAD_SIGNAL=ON >"$work/setup.log" 2>&1 || { tail -30 "$work/setup.log"; exit 1; }
echo "box64: building (several minutes)"
# Up to ~1 GB per compiler on the biggest files: do not start more than memory allows.
jobs=$(awk -v n="$(nproc)" '/^MemAvailable/ {j = int($2 / 1000000); if (j < 1) j = 1; if (j > n) j = n; print j}' /proc/meminfo)
ninja -C build -j"${jobs:-2}" >"$work/build.log" 2>&1 || { tail -30 "$work/build.log"; exit 1; }
ninja -C build install >"$work/install.log" 2>&1 || { tail -30 "$work/install.log"; exit 1; }
/usr/local/bin/box64 --version
mkdir -p /usr/local/share/applications
cat >/usr/local/share/applications/archdroid-box64.desktop <<'D'
[Desktop Entry]
Type=Application
Name=box64
GenericName=x86-64 Linux programs
GenericName[it]=Programmi Linux x86-64
Exec=/usr/local/bin/box64 %f
Icon=application-x-executable
Terminal=true
NoDisplay=true
MimeType=application/x-executable;application/x-pie-executable;
D
mkdir -p "${stamp%/*}"
echo "$version" >"$stamp"
echo ARCHDROID_EXTRA_OK
