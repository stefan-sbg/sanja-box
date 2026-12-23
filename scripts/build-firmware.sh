#!/usr/bin/env bash
# Builds the firmware inside the ESP-IDF Docker image.
# Usage: scripts/build-firmware.sh [idf.py args...]   (default: build)
# First builds the Web App (scripts/build-webapp.sh), because the firmware
# build embeds webapp/dist in the app image; SANJA_SKIP_WEBAPP=1 skips
# that and uses the existing webapp/dist.
# With SANJA_IN_CONTAINER=1 it runs directly, e.g. in CI inside the image;
# webapp/dist must then exist already.
# SANJA_VARIANT chooses a build variant:
#   mp3     SD Folders only
#   cspot   Spotify on the box itself through cspot (docs/adr/0004)
#   bridge  Spotify through the Spotify Bridge (docs/adr/0005)
#   bridge-tone  the same, but it only plays the bridge's test tone (README,
#           "Testing the Wi-Fi")
# Each has its own build directory (build-<variant>/) and configuration
# (sdkconfig.<variant>.local, made from the defaults by the first build), so
# they can be built side by side. Without SANJA_VARIANT the build uses build/
# and sdkconfig, as plain idf.py does: SD Folders only, unless sdkconfig (or
# for a fresh build the files of SDKCONFIG_DEFAULTS) says otherwise.
# Only cspot needs its git submodule (third_party/cspot): it generates its
# protobuf code with nanopb, which needs Python protobuf and protoc; the
# first such build installs them into build-pydeps/ (needs internet once).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="${IDF_IMAGE:-espressif/idf:v5.5.1}"
VARIANT="${SANJA_VARIANT:-}"

SDKCONFIG_FILE="$ROOT/sdkconfig"
VARIANT_ARGS=()
if [[ -n "$VARIANT" ]]; then
    case "$VARIANT" in
        mp3) SDKCONFIG_DEFAULTS="sdkconfig.defaults" ;;
        cspot) SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.spotify" ;;
        bridge) SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.bridge" ;;
        bridge-tone) SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.bridge;sdkconfig.bridge-tone" ;;
        *)
            echo "unknown SANJA_VARIANT '$VARIANT': use mp3, cspot, bridge or bridge-tone" >&2
            exit 1
            ;;
    esac
    export SDKCONFIG_DEFAULTS
    SDKCONFIG_FILE="$ROOT/sdkconfig.$VARIANT.local"
    VARIANT_ARGS=(-B "$ROOT/build-$VARIANT" -D "SDKCONFIG=$SDKCONFIG_FILE")
fi

if [[ "${SANJA_IN_CONTAINER:-0}" != "1" ]]; then
    if [[ "${SANJA_SKIP_WEBAPP:-0}" != "1" ]]; then
        "$ROOT/scripts/build-webapp.sh"
    fi
    exec docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -e SANJA_IN_CONTAINER=1 \
        -e SANJA_VARIANT="$VARIANT" \
        ${SDKCONFIG_DEFAULTS:+-e SDKCONFIG_DEFAULTS="$SDKCONFIG_DEFAULTS"} \
        -v "$ROOT":/project -w /project "$IMAGE" scripts/build-firmware.sh "$@"
fi

# Does this build contain cspot? It is the receiver whenever Spotify is on,
# unless the Spotify Bridge is chosen (main/Kconfig.projbuild).
cspot_on() {
    local files=("$SDKCONFIG_FILE") paths=() file
    if [[ ! -f "$SDKCONFIG_FILE" ]]; then
        IFS=';' read -ra files <<< "${SDKCONFIG_DEFAULTS:-sdkconfig.defaults}"
    fi
    for file in "${files[@]}"; do
        if [[ "$file" != /* ]]; then file="$ROOT/$file"; fi
        if [[ -f "$file" ]]; then paths+=("$file"); fi
    done
    if [[ ${#paths[@]} -eq 0 ]]; then return 1; fi
    grep -q '^CONFIG_SANJA_SPOTIFY=y' "${paths[@]}" && ! grep -q '^CONFIG_SANJA_SPOTIFY_BRIDGE=y' "${paths[@]}"
}

if cspot_on; then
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
idf.py "${VARIANT_ARGS[@]}" "$@"
