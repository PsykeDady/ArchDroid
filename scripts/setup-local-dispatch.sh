#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/termux-shell.sh"
termux_sh 'set -e; export PATH=/data/data/com.termux/files/usr/bin:/system/bin; f=files/home/.termux/termux.properties; mkdir -p files/home/.termux; if test -f "$f"; then test -e "$f.archdroid-backup" || cp -p "$f" "$f.archdroid-backup"; fi; touch "$f"; sed -i "/^[[:space:]]*allow-external-apps[[:space:]]*=/d" "$f"; printf "\nallow-external-apps = true\n" >> "$f"; printf "#!/data/data/com.termux/files/usr/bin/bash\ncat /proc/self/attr/current > /data/data/com.termux/files/home/arch-local-context.txt\n" > files/usr/bin/arch-local-context; chmod 700 files/usr/bin/arch-local-context; termux-reload-settings'
