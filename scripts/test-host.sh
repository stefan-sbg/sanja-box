#!/usr/bin/env bash
# Builds and runs the Box Core host tests inside the ESP-IDF Docker image.
# Usage: scripts/test-host.sh   (needs Docker; nothing is installed locally)
# With SANJA_IN_CONTAINER=1 it runs directly, e.g. in CI inside the image.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="${IDF_IMAGE:-espressif/idf:v5.5.1}"

if [[ "${SANJA_IN_CONTAINER:-0}" != "1" ]]; then
    exec docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e SANJA_IN_CONTAINER=1 \
        -v "$ROOT":/project -w /project "$IMAGE" scripts/test-host.sh
fi

cmake -S "$ROOT/test/host" -B "$ROOT/build-host" -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build "$ROOT/build-host"
ctest --test-dir "$ROOT/build-host" --output-on-failure
