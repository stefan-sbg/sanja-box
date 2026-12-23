"""Whether something plays, so that an update of Soloist never interrupts the Child.

The service knows, the update (soloist_update.py, another process with other
rights) asks it over a Unix socket: connect, and the answer is one line,
"playing" or "quiet".
"""

import asyncio
import socket
import time
from collections.abc import Callable
from pathlib import Path

# Long enough that a short pause does not count as the end.
QUIET_AFTER_S = 5 * 60


class Playing:
    """Something plays as long as sound keeps going to the box.

    There is deliberately no way to say that it started or stopped: whoever
    forgets the second, or hangs before it, would keep Soloist from being
    updated until it expires.
    """

    def __init__(self, clock: Callable[[], float] = time.monotonic):
        self._clock = clock
        self._last_sound: float | None = None

    def sound_sent(self) -> None:
        """Call it for every piece of a Context's sound that is sent to the box; it costs nothing."""
        self._last_sound = self._clock()

    def is_playing(self) -> bool:
        return self._last_sound is not None and self._clock() - self._last_sound < QUIET_AFTER_S


async def answer(path: Path, playing: Playing) -> asyncio.Server:
    """Answers everybody who may open the socket, until the server is closed."""

    async def tell(_: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        writer.write(b"playing\n" if playing.is_playing() else b"quiet\n")
        writer.close()

    return await asyncio.start_unix_server(tell, path)


def ask(path: Path, timeout_s: float = 5) -> bool | None:
    """None if it cannot be told."""
    try:
        with socket.socket(socket.AF_UNIX) as connection:
            connection.settimeout(timeout_s)
            connection.connect(str(path))
            with connection.makefile("rb") as reply:
                return {b"playing\n": True, b"quiet\n": False}.get(reply.readline(16))
    except OSError:
        return None
