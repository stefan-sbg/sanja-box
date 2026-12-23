#!/usr/bin/env bash
# Runs the tests of the Spotify Bridge's service (bridge/) with a simulated
# box. Needs only Python >= 3.12, no packages.
# Usage: scripts/test-bridge.sh [unittest arguments, e.g. -v or -k wrong_code]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT/bridge"
exec python3 -X dev -m unittest discover -s tests -t . "$@"
