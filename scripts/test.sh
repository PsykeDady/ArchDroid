#!/usr/bin/env bash
# Execute the real device integration check, including a rebuild.
set -euo pipefail
exec "$(dirname "$0")/dev-cycle.sh" "$@"
