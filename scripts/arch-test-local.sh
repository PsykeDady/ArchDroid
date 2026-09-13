#!/usr/bin/env bash
# Automated ADB regression; this is NOT the manual USB-disconnected proof.
set -euo pipefail
source "$(dirname "$0")/termux-shell.sh"
termux_sh "$(cat <<'TERMUX'
set -e
export PATH=/data/data/com.termux/files/usr/bin:/system/bin
export ARCHDROID_SESSION_LABEL=regression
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
arch-status | grep -E 'ACTIVE session-regression-'
arch-stop regression
wait "$supervisor"
if arch-status | grep -q -E 'ACTIVE session-regression-'; then
    echo 'Regression session still active after stop' >&2
    exit 1
fi
echo INACTIVE-REGRESSION
arch-doctor
echo PASS-LOCAL-COMMAND-REGRESSION
TERMUX
)"
