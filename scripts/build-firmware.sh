#!/usr/bin/env bash
# Builds the firmware inside the ESP-IDF Docker image.
# Usage: scripts/build-firmware.sh [idf.py args...]   (default: build)
# First builds the Web App (scripts/build-webapp.sh), because the firmware
# build embeds webapp/dist in the app image; SANJA_SKIP_WEBAPP=1 skips
# that and uses the existing webapp/dist.
# With SANJA_IN_CONTAINER=1 it runs directly, e.g. in CI inside the image;
# webapp/dist must then exist already.
# Spotify is off unless CONFIG_SANJA_SPOTIFY=y (in sdkconfig, or for a fresh
# build in the files of SDKCONFIG_DEFAULTS, e.g.
# SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.spotify"). Only then is
# cspot (third_party/cspot, a git submodule) needed: it generates its
# protobuf code with nanopb, which needs Python protobuf and protoc; the
# first such build installs them into build-pydeps/ (needs internet once).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="${IDF_IMAGE:-espressif/idf:v5.5.1}"

if [[ "${SANJA_IN_CONTAINER:-0}" != "1" ]]; then
    if [[ "${SANJA_SKIP_WEBAPP:-0}" != "1" ]]; then
        "$ROOT/scripts/build-webapp.sh"
    fi
    exec docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e SANJA_IN_CONTAINER=1 \
        ${SDKCONFIG_DEFAULTS:+-e SDKCONFIG_DEFAULTS="$SDKCONFIG_DEFAULTS"} \
        -v "$ROOT":/project -w /project "$IMAGE" scripts/build-firmware.sh "$@"
fi

# Is Spotify switched on for this build?
spotify_on() {
    if [[ -f "$ROOT/sdkconfig" ]]; then
        grep -q '^CONFIG_SANJA_SPOTIFY=y' "$ROOT/sdkconfig"
        return
    fi
    local defaults
    IFS=';' read -ra defaults <<< "${SDKCONFIG_DEFAULTS:-sdkconfig.defaults}"
    for file in "${defaults[@]}"; do
        if grep -qs '^CONFIG_SANJA_SPOTIFY=y' "$ROOT/$file"; then return 0; fi
    done
    return 1
}

if spotify_on; then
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
fi

if [[ $# -eq 0 ]]; then set -- build; fi
idf.py "$@"
