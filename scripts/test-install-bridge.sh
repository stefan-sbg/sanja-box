#!/usr/bin/env bash
# Installs the Spotify Bridge in a Debian (Trixie) container with systemd and
# checks it from the outside, with a stand-in for Soloist: nothing is downloaded
# from Spotify. Needs Docker, internet access for apt and a privileged container.
# Usage: scripts/test-install-bridge.sh [unittest arguments, e.g. -v]
# With KEEP=1 the container stays afterwards to look around in.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE=sanja-bridge-install-test
CONTAINER="$IMAGE-$$"

docker build -q -t "$IMAGE" "$ROOT/bridge/install_test" >/dev/null
cleanup() {
    if [[ "${KEEP:-0}" == 1 ]]; then
        echo "Kept: docker exec -it $CONTAINER bash; remove it with docker rm -f $CONTAINER"
    else
        docker rm -f "$CONTAINER" >/dev/null
    fi
}
trap cleanup EXIT
# The tests play Spotify's download server; the real one stays out of reach.
docker run -d --add-host soloist-builds.spotifycdn.com:127.0.0.1 --name "$CONTAINER" --memory 2g --privileged --cgroupns private \
    --tmpfs /run --tmpfs /tmp -v "$ROOT/bridge:/repo/bridge:ro" "$IMAGE" >/dev/null

run_tests() {
    local class="$1"
    shift
    docker exec "$CONTAINER" sh -c 'for i in $(seq 60); do
        case "$(systemctl is-system-running)" in running|degraded) exit 0;; esac; sleep 1; done; exit 1'
    docker exec -e PYTHONDONTWRITEBYTECODE=1 -w /repo/bridge "$CONTAINER" \
        python3 -m unittest --failfast "install_test.installation.$class" "$@"
}
run_tests Installation "$@"
run_tests Update "$@"
docker kill "$CONTAINER" >/dev/null  # a power cut
docker start "$CONTAINER" >/dev/null
run_tests AfterPowerCut "$@"
