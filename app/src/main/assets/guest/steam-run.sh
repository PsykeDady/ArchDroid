#!/bin/bash
# ArchDroid: runs in place of Valve's container (SteamLinuxRuntime*/_v2-entry-point, see steam-shim.c)
# with the same arguments: [--verb=X ...] -- COMMAND [ARGS...]. Starts the command directly.
lib=/usr/local/lib/archdroid
while (($#)); do
    [[ $1 == -- ]] && { shift; break; }
    [[ $1 == --* ]] || break
    shift
done
# Games get the system's libraries, not the client's own.
unset LD_LIBRARY_PATH STEAM_RUNTIME STEAM_STEAMRT_RECURSION_GUARD
export LD_PRELOAD="$lib/proton-shim.so:$lib/steam-shim.so"
log=$HOME/.local/share/Steam/logs/archdroid-game.log
[[ -f $log && $(stat -c %s "$log") -gt 1000000 ]] && mv -f "$log" "$log.old"
{ date; printf '%q ' "$@"; echo; } >>"$log"
exec "$@" >>"$log" 2>&1
