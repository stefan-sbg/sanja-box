"""Keeps avahi away while Soloist announces itself for the pairing.

Both want UDP port 5353, and with avahi there Soloist may stay invisible in
the Spotify app (spotify/soloist#1).
"""

import os
import subprocess
import time
from contextlib import contextmanager
from pathlib import Path

from .console import say

UNITS = ("avahi-daemon.socket", "avahi-daemon.service")

# Runs as root next to the script and starts avahi again when the script's end
# of the pipe closes: at the end of the pairing, but also after an abort, a
# lost connection or a kill. sudo might ask for a password by then, so this is
# arranged before avahi is stopped. After an hour it starts avahi in any case.
_GUARD = """
exec 3< "$1"
shift
setsid sh -c 'trap "" HUP INT TERM
timeout 3600 cat <&3
systemctl start "$@"' guard "$@" < /dev/null > /dev/null 2>&1 &
systemctl stop "$@"
"""


def _active() -> list[str]:
    return [
        unit
        for unit in UNITS
        if subprocess.run(["systemctl", "is-active", "--quiet", unit], stderr=subprocess.DEVNULL).returncode == 0
    ]


@contextmanager
def avahi_stopped(directory: Path):
    units = _active()
    if not units:
        yield
        return
    pipe = directory / "avahi-guard"
    pipe.unlink(missing_ok=True)
    os.mkfifo(pipe, 0o600)
    # Read and write, so that it opens at once; not inherited by children.
    held = os.open(pipe, os.O_RDWR | os.O_CLOEXEC)
    try:
        subprocess.run(["sudo", "sh", "-c", _GUARD, "guard", str(pipe), *units], check=True)
        yield
    finally:
        os.close(held)
        deadline = time.monotonic() + 10
        while set(_active()) < set(units) and time.monotonic() < deadline:
            time.sleep(0.1)
        if set(_active()) < set(units):
            say("Achtung: avahi läuft nicht wieder. Bitte eingeben: sudo systemctl start avahi-daemon")
        pipe.unlink(missing_ok=True)
