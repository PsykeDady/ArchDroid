#!/bin/bash
# ArchDroid optional component: Valve's ARM64 Steam client (experimental, unsupported by Valve).
#   steam-setup.sh [USER]   USER: also download the client into that user's home now
# Packages from Arch Linux ARM, everything else from Valve's servers. Run by the app as root.
set -euo pipefail
lib=/usr/local/lib/archdroid
revision=1
# -u: no partial upgrades (the new packages may need newer libraries).
pacman -Syu --needed --noconfirm python curl gcc xorg-xwayland util-linux libx11 libxrandr libxtst libxrender \
    gtk3 libnotify libxi libxext libxfixes libxdamage libxcomposite libxinerama libxcb libsm libice libxkbcommon libva libvdpau \
    libglvnd libdrm mesa libpulse libpipewire alsa-lib openal libsndfile dbus glib2 nss nspr libnm libcups libibus \
    at-spi2-core cairo pango gdk-pixbuf2 fontconfig freetype2 expat sdl2-compat libssh2 bzip2 brotli zstd kdialog lsof
python3 "$lib/steam-client.py" runtime
# The client sets this locale itself, whatever the desktop language is.
if ! locale -a | grep -qx en_US.utf8; then
    grep -q '^en_US.UTF-8 ' /etc/locale.gen || echo 'en_US.UTF-8 UTF-8' >>/etc/locale.gen
    locale-gen
fi
gcc -shared -fPIC -O2 -Wall -o "$lib/steam-shim.so.new" "$lib/steam-shim.c" -ldl
mv -f "$lib/steam-shim.so.new" "$lib/steam-shim.so"
gcc -shared -fPIC -O2 -Wall -o "$lib/proton-shim.so.new" "$lib/proton-shim.c" -ldl
mv -f "$lib/proton-shim.so.new" "$lib/proton-shim.so"
gcc -O2 -Wall -o "$lib/steam-lsof.new" "$lib/steam-lsof.c"
mv -f "$lib/steam-lsof.new" "$lib/steam-lsof"
chmod 755 "$lib/steam-run.sh"
# The launcher itself stays in $lib, where every app update refreshes it.
printf '#!/bin/sh\nexec bash %s/steam-launch.sh "$@"\n' "$lib" >/usr/local/bin/steam
chmod 755 /usr/local/bin/steam
mkdir -p /usr/local/share/applications
cat >/usr/local/share/applications/steam.desktop <<'D'
[Desktop Entry]
Type=Application
Name=Steam
Comment=Valve's game store and launcher (ARM64, experimental)
Comment[it]=Negozio e giochi di Valve (ARM64, sperimentale)
Exec=/usr/local/bin/steam %U
Icon=applications-games
Categories=Game;
MimeType=x-scheme-handler/steam;x-scheme-handler/steamlink;
StartupNotify=false
D
user=${1:-}
if [[ -n $user && $user != root ]] && home=$(getent passwd "$user" | cut -d: -f6) && [[ -d $home ]]; then
    # Files belong to the app's Android user either way: PRoot shows them as the current user's.
    HOME=$home python3 "$lib/steam-client.py" client
fi
mkdir -p "$lib/extras"
echo "$revision" >"$lib/extras/steam"
echo ARCHDROID_EXTRA_OK
