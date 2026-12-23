#!/usr/bin/env bash
# Tests the whole way of the sound in real time: a simulated Soloist, a real
# PulseAudio with the bridge's configuration, the real bridge service, and the
# box's own link and stream code, built for the PC. Needs Docker, takes about a
# minute. SHOW_LOG=1 shows the service's log.
# Usage: scripts/test-bridge-chain.sh [unittest arguments, e.g. -v]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IDF="${IDF_IMAGE:-espressif/idf:v5.5.1}"
IMAGE=sanja-bridge-chain-test

docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$ROOT":/project -w /project "$IDF" sh -c '
    cmake -S test/host -B build-host -G Ninja -DCMAKE_BUILD_TYPE=Debug >/dev/null &&
    cmake --build build-host --target chain_box'
docker build -q -t "$IMAGE" "$ROOT/bridge/chain_test" >/dev/null
exec docker run --rm --init --memory 2g -e SHOW_LOG="${SHOW_LOG:-}" \
    -v "$ROOT/bridge:/repo/bridge:ro" -v "$ROOT/build-host/chain_box:/build/chain_box:ro" \
    "$IMAGE" python3 -m unittest chain_test.test_chain "$@"
