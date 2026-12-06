#!/usr/bin/env bash
# Builds the firmware inside the ESP-IDF Docker image.
# Usage: scripts/build-firmware.sh [idf.py args...]   (default: build)
# First builds the Web App (scripts/build-webapp.sh), because the firmware
# build packs webapp/dist into the LittleFS image; SANJA_SKIP_WEBAPP=1 skips
# that and uses the existing webapp/dist.
# With SANJA_IN_CONTAINER=1 it runs directly, e.g. in CI inside the image;
# webapp/dist must then exist already.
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

if [[ $# -eq 0 ]]; then set -- build; fi
idf.py "$@"
