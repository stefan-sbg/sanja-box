#!/bin/sh
# Test 1 of the Spotify Bridge, for the Parent at the Raspberry Pi:
#   bridge/test1/test1.sh          (see README.md; --hilfe lists the options)
command -v python3 > /dev/null || { echo "Es fehlt python3: sudo apt install python3" >&2; exit 1; }
cd "$(dirname "$0")" && exec python3 -m soloist_test "$@"
