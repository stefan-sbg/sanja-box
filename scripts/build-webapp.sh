#!/usr/bin/env bash
# Builds the Web App into webapp/dist (gzipped), which the firmware build
# embeds in the app image (components/web_app). Uses the local npm if there is one (Node >= 22),
# otherwise the node:22 Docker image.
# Usage: scripts/build-webapp.sh
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NODE_IMAGE="${NODE_IMAGE:-node:22}"

if command -v npm > /dev/null; then
    cd "$ROOT/webapp"
    npm ci --no-audit --no-fund
    npm run build
else
    docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$ROOT":/project -w /project/webapp "$NODE_IMAGE" \
        sh -c 'npm ci --no-audit --no-fund && npm run build'
fi
