#!/usr/bin/env bash
# Automated ADB regression; this is NOT the manual USB-disconnected proof.
set -euo pipefail
source "$(dirname "$0")/termux-shell.sh"
termux_sh "$(cat <<'TERMUX'
set -e
export PATH=/data/data/com.termux/files/usr/bin:/system/bin
arch-start /bin/sh -ec 'test "$(uname -m)" = aarch64; test -f /etc/arch-release'
arch-start /bin/sh -ec 'test "$1" = "spaces and \"quotes\""' test 'spaces and "quotes"'
set +e
arch-start /bin/sh -c "exit 37"
rc=$?
set -e
test "$rc" = 37
arch-status | tee files/home/arch-local-regression-status.txt
grep -q "exit=37" files/home/arch-local-regression-status.txt
arch-start /bin/sh -c "sleep 120" > files/home/arch-local-regression.log 2>&1 < /dev/null &
supervisor=$!
sleep 1
arch-status | grep ACTIVE
arch-stop
wait "$supervisor"
arch-status | grep INACTIVE
arch-doctor
echo PASS-LOCAL-COMMAND-REGRESSION
TERMUX
)"
