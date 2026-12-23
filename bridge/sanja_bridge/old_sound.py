"""Tells the sound from before Soloist went to another Track from that after it.

Soloist throws away what it has not played yet and reports the new Track, but
some old sound still comes: what is in the pipe, what PulseAudio had rendered,
and what it renders until it has heard of that, which takes longer on a busy
computer. Nothing marks where it ends. But then nothing comes at all while
Soloist loads, so whatever follows a gap is new.

If Soloist is too quick for a gap, everything until it says that it plays counts
as old, and then as much as there may usually be. That can cost the first 46 ms
of the new Track, which is better than a blip of the old one.
"""

from collections.abc import Callable

from .sound_pipe import PIPE_BYTES

GAP_S = 0.05  # PulseAudio refills the pipe within a few milliseconds
MOST_BYTES = 2 * PIPE_BYTES  # in the pipe, and a block that PulseAudio has rendered


class OldSound:
    def __init__(self, clock: Callable[[], float]):
        self._clock = clock
        self.may_come()

    def may_come(self) -> None:
        """Soloist has just gone to another Track."""
        self._left = MOST_BYTES
        self._empty_since: float | None = None

    def is_over(self) -> None:
        self._left = 0

    def pipe_is_empty(self) -> None:
        """To be called again and again while it is: only seeing it twice makes a gap."""
        now = self._clock()
        if self._empty_since is None:
            self._empty_since = now
        elif now - self._empty_since >= GAP_S:
            self._left = 0

    def without(self, sound: bytes, is_playing: bool) -> bytes:
        """What is new of the next sound from the pipe. is_playing: what Soloist says."""
        self._empty_since = None
        if not self._left:
            return sound
        if not is_playing:
            self._left = MOST_BYTES
            return b""
        old = min(self._left, len(sound))
        self._left -= old
        return sound[old:]
