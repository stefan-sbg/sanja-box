#!/usr/bin/env bash
# Runs the tests of the Spotify Bridge's service (bridge/) with a simulated
# box and a simulated Soloist. Needs Python >= 3.12 with the package websockets
# (python3-websockets in Debian); without it, one is put into build-bridge-venv/
# (needs internet once).
# Without arguments the test modules run side by side, as many of them wait in
# real time; with arguments one after the other.
# Usage: scripts/test-bridge.sh [unittest arguments, e.g. -v or -k wrong_code]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PYTHON=python3
if ! python3 -c "import websockets.asyncio.client" 2>/dev/null; then
    VENV="$ROOT/build-bridge-venv"
    if [[ ! -f "$VENV/.installed" ]]; then
        python3 -m venv "$VENV"
        "$VENV/bin/pip" install --quiet websockets==15.0.1  # as in Raspberry Pi OS (Trixie)
        touch "$VENV/.installed"
    fi
    PYTHON="$VENV/bin/python"
fi
cd "$ROOT/bridge"
if (($#)); then
    exec "$PYTHON" -X dev -m unittest discover -s tests -t . "$@"
fi

LOGS="$(mktemp -d)"
trap 'rm -rf "$LOGS"' EXIT
declare -A RUNNING
for file in tests/test_*.py; do
    module="$(basename "$file" .py)"
    "$PYTHON" -X dev -m unittest "tests.$module" >"$LOGS/$module" 2>&1 &
    RUNNING[$module]=$!
done
failed=0
for module in "${!RUNNING[@]}"; do
    if wait "${RUNNING[$module]}"; then
        echo "$module: $(grep '^Ran ' "$LOGS/$module")"
    else
        failed=1
        cat "$LOGS/$module"
        echo "$module: FAILED"
    fi
done
exit $failed
