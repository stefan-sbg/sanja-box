#!/usr/bin/env bash
# Runs the tests of Test 1 in Debian Trixie containers with real PulseAudio:
# all of them in three parts at the same time, or the given ones in one go.
# Usage: bridge/test1/run-tests.sh [unittest arguments]   (needs Docker)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IMAGE=sanja-box-test1
PARTS=3  # the named ones in tests/part.py and the rest

docker build --quiet --tag "$IMAGE" "$HERE/tests" > /dev/null
RUN=(docker run --rm --init --memory 1g --volume "$HERE":/test1:ro)
[[ $# -eq 0 ]] || exec "${RUN[@]}" "$IMAGE" python3 -m unittest "$@"

LOGS="$(mktemp -d)"
NAME="sanja-box-test1-$$"
tidy_up() {
    for part in $(seq "$PARTS"); do
        docker rm --force "$NAME-$part" > /dev/null 2>&1 || true
    done
    rm -rf "$LOGS"
}
trap tidy_up EXIT
trap 'exit 130' INT TERM

pids=()
for part in $(seq "$PARTS"); do
    "${RUN[@]}" --name "$NAME-$part" "$IMAGE" python3 -m tests.part "$part" > "$LOGS/$part" 2>&1 &
    pids+=($!)
done

failed=()
for part in $(seq "$PARTS"); do
    if wait "${pids[part - 1]}"; then
        echo "Part $part: OK, $(grep '^Ran ' "$LOGS/$part")"
    else
        failed+=("$part")
        echo "Part $part: FAILED"
    fi
done
# One after the other and last, so that they can be read.
for part in "${failed[@]}"; do
    printf '\n===== Part %s =====\n' "$part"
    cat "$LOGS/$part"
done
[[ ${#failed[@]} -eq 0 ]] || { printf '\nFAILED: part %s\n' "${failed[*]}"; exit 1; }
