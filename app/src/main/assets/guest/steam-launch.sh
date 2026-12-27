#!/bin/bash
# ArchDroid: starts Valve's ARM64 Steam client (run by /usr/local/bin/steam).
# The first start of each user downloads the client into that user's home.
lib=/usr/local/lib/archdroid
root=$HOME/.local/share/Steam
problem() {
    echo "Steam: $1" >&2
    command -v kdialog >/dev/null && [[ ! -t 2 ]] && kdialog --title Steam --error "$1"
    exit 1
}
[[ $(id -u) != 0 ]] || problem "Avvia Steam da un utente normale, non da root."
if [[ ! -x $root/steamrtarm64/steam || ! -e $root/package/archdroid-client ]]; then
    # From the menu there is no terminal: open one to show the download.
    [[ -t 1 ]] || exec konsole -e /usr/local/bin/steam "$@"
    if ! python3 "$lib/steam-client.py" client; then
        read -rp "Download non riuscito. Premi Invio per chiudere." _
        exit 1
    fi
fi
# Steam draws its own title bar, which does not move the window here (neither finger nor mouse:
# the client never asks the window manager). Give its windows Plasma's title bar, once: the rule
# then belongs to the user (System Settings > Window rules).
rules=${XDG_CONFIG_HOME:-$HOME/.config}/kwinrulesrc
if command -v kwriteconfig6 >/dev/null && ! grep -qs '^\[archdroid-steam\]' "$rules"; then
    set_rule() { kwriteconfig6 --file kwinrulesrc --group archdroid-steam --key "$@"; }
    set_rule Description "Steam: barra del titolo (ArchDroid)"
    set_rule wmclass steam
    set_rule wmclassmatch 1
    set_rule types 1
    set_rule noborder --type bool false
    set_rule noborderrule 2
    list=$(kreadconfig6 --file kwinrulesrc --group General --key rules)
    list=${list:+$list,}archdroid-steam
    kwriteconfig6 --file kwinrulesrc --group General --key rules "$list"
    kwriteconfig6 --file kwinrulesrc --group General --key count "$(tr ',' '\n' <<<"$list" | wc -l)"
    dbus-send --session --type=method_call --dest=org.kde.KWin /KWin org.kde.KWin.reconfigure 2>/dev/null || true
fi
mkdir -p "$root/logs"
# (Not steamrtarm64/libs: its older libnghttp2 breaks the system's libcurl in every child program.)
# The client believes it already runs inside Valve's container: PRoot cannot create one.
export STEAM_RUNTIME=1 STEAM_STEAMRT_RECURSION_GUARD=1
export LD_LIBRARY_PATH="$root/steamrtarm64:$lib/steamrt${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export LD_PRELOAD="$lib/steam-shim.so${LD_PRELOAD:+:$LD_PRELOAD}"
cd "$root" || exit 1
# -steamdeck keeps the client on the channel in package/beta. Browser sandboxes need namespaces
# Android denies. Its web pages draw on the CPU; experiment: `touch ~/.archdroid-steam-gpu` draws
# them with Turnip (flags as in DroidDeck's session).
web=(-cef-disable-gpu)
[[ -e $HOME/.archdroid-steam-gpu ]] && web=(-cef-force-gpu -cef-use-gl=angle -cef-use-angle=vulkan)
channel=$(<"$root/package/beta")
for ((try = 0; try < 5; try++)); do
    "$root/steamrtarm64/steam" -clientbeta "$channel" -steamdeck -no-cef-sandbox \
        "${web[@]}" -cef-ozone-platform=x11 "$@" >>"$root/logs/archdroid-steam.log" 2>&1
    code=$?
    ((code == 42)) || exit "$code" # 42 = restart after a self-update
done
unset LD_LIBRARY_PATH
problem "Steam continua a riavviarsi. Log: $root/logs/archdroid-steam.log"
