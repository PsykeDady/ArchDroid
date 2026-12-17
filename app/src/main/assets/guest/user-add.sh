#!/bin/bash
# ArchDroid: create a desktop user with administrator rights (wheel -> sudo).
#   user-add.sh NAME PASSWORD_FILE
# Runs as (PRoot-faked) root. The app writes the password to a private file in /tmp.
set -euo pipefail
name=$1 secret=$2
[[ $name =~ ^[a-z_][a-z0-9_-]{0,31}$ && $name != root ]] || { echo "ERROR: invalid user name: $name"; exit 31; }
if id -u "$name" >/dev/null 2>&1; then echo "ERROR: user $name already exists"; exit 32; fi
password=$(<"$secret")
rm -f "$secret"
[[ -n $password ]] || { echo "ERROR: empty password"; exit 33; }

# Groups proposed by the operator; ones missing from this release's filesystem package are skipped.
groups=()
for group in wheel video audio sys lp storage scanner games network disk input; do
    getent group "$group" >/dev/null && groups+=("$group") || echo "group $group not present, skipped"
done
useradd -m -g users -G "$(IFS=,; echo "${groups[*]}")" -s /bin/bash "$name"
printf '%s:%s\n' "$name" "$password" | chpasswd
# desktop-setup.sh installs sudo and enables %wheel; repeat the rule in case of an older setup.
if [[ -d /etc/sudoers.d ]]; then
    echo '%wheel ALL=(ALL:ALL) ALL' >/etc/sudoers.d/10-archdroid-wheel
    chmod 440 /etc/sudoers.d/10-archdroid-wheel
fi
# PRoot does not emulate setgroups(): sudo must read the user's groups from /etc/group.
grep -q '^Set group_source' /etc/sudo.conf 2>/dev/null || echo 'Set group_source dynamic' >>/etc/sudo.conf
id "$name"
echo ARCHDROID_USER_OK
