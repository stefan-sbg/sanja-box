#!/usr/bin/env bash
# Runs the tests of Test 1 in a Debian Trixie container with real PulseAudio.
# Usage: bridge/test1/run-tests.sh [unittest arguments]   (needs Docker)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IMAGE=sanja-box-test1

docker build --quiet --tag "$IMAGE" "$HERE/tests" > /dev/null
[[ $# -gt 0 ]] || set -- discover --start-directory tests --top-level-directory .
exec docker run --rm --init --memory 1g --volume "$HERE":/test1:ro "$IMAGE" python3 -m unittest "$@"
