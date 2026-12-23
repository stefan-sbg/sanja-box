"""How fast sound is taken from its source."""

import time
from collections.abc import Callable

SAMPLE_RATE = 44100
SLACK_S = 0.05  # how much lost time is made up for; more would be a burst the source cannot follow


class Pace:
    """Fast until the box can start to play, then a little faster than it plays, so that its buffer fills.

    How fast Soloist can go is why it is limited at all: from about 1.2x on
    it is said to run dry, which inserts silence.
    """

    def __init__(
        self,
        start_speed: float = 4,
        start_s: float = 0.5,
        speed: float = 1.1,
        clock: Callable[[], float] = time.monotonic,
    ):
        self._settings = (start_speed, start_s, speed, clock)
        self._start_speed = start_speed
        self._start_frames = start_s * SAMPLE_RATE
        self._speed = speed
        self._clock = clock
        self._due = clock()
        self._frames = 0

    def restarted(self) -> "Pace":
        """The same for another stream."""
        return Pace(*self._settings)

    def delay(self) -> float:
        """Seconds until more sound may be taken."""
        return max(0.0, self._due - self._clock())

    def passed(self, frames: int) -> None:
        """That many sample frames were taken."""
        speed = self._start_speed if self._frames < self._start_frames else self._speed
        self._frames += frames
        self._due = max(self._due, self._clock() - SLACK_S) + frames / SAMPLE_RATE / speed
