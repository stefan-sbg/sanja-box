#!/usr/bin/env bash
# Builds the firmware inside the ESP-IDF Docker image.
# Usage: scripts/build-firmware.sh [idf.py args...]   (default: build)
# First builds the Web App (scripts/build-webapp.sh), because the firmware
# build packs webapp/dist into the LittleFS image; SANJA_SKIP_WEBAPP=1 skips
# that and uses the existing webapp/dist.
# With SANJA_IN_CONTAINER=1 it runs directly, e.g. in CI inside the image;
# webapp/dist must then exist already.
# cspot (third_party/cspot, a git submodule) generates its protobuf code with
# nanopb, which needs Python protobuf and protoc; the first build installs
# them into build-pydeps/ (needs internet once).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="${IDF_IMAGE:-espressif/idf:v5.5.1}"

if [[ "${SANJA_IN_CONTAINER:-0}" != "1" ]]; then
    if [[ "${SANJA_SKIP_WEBAPP:-0}" != "1" ]]; then
        "$ROOT/scripts/build-webapp.sh"
    fi
    exec docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e SANJA_IN_CONTAINER=1 \
        -v "$ROOT":/project -w /project "$IMAGE" scripts/build-firmware.sh "$@"
fi

if [[ ! -f "$ROOT/third_party/cspot/cspot/bell/CMakeLists.txt" ]]; then
    echo "cspot is missing: run 'git submodule update --init --recursive'" >&2
    exit 1
fi

# nanopb's generator: protobuf 4 (cspot's nanopb predates protobuf 5) and
# grpcio-tools for protoc.
PYDEPS="$ROOT/build-pydeps"
if [[ ! -f "$PYDEPS/.installed" ]]; then
    python -m pip install --quiet --target "$PYDEPS" "grpcio-tools==1.62.3" "protobuf>=4.21,<5"
    touch "$PYDEPS/.installed"
fi
export PYTHONPATH="$PYDEPS${PYTHONPATH:+:$PYTHONPATH}"

if [[ $# -eq 0 ]]; then set -- build; fi
idf.py "$@"
