"""Pauses what Soloist plays although the box did not ask for it, for example because of a Spotify app.

The box never hears it anyway: only a Context it asked for is sent. So there is
no hurry, and whoever keeps pressing Play is not answered faster than every few
seconds.
"""

import asyncio
import logging
from collections.abc import Callable

from .soloist import Soloist

log = logging.getLogger(__name__)

AGAIN_S = 2  # at most one pause in this time, and another one if it had no effect


class Uninvited:
    def __init__(self, soloist: Soloist, is_wanted: Callable[[], bool]):
        """is_wanted: whether the box waits for what Soloist plays, or hears it."""
        self._soloist = soloist
        self._is_wanted = is_wanted
        self._again: asyncio.TimerHandle | None = None

    def check(self) -> None:
        """To be called whenever Soloist has reported something or the box wants something else."""
        if self._again or not self._is_there():
            return
        if not self._soloist.is_pausing:  # else see whether that helps
            log.info("pausing Soloist: it plays, but not for the box")
            self._soloist.pause()
        self._check_again()

    def stop(self) -> None:
        if self._again:
            self._again.cancel()
            self._again = None

    def _is_there(self) -> bool:
        return self._soloist.plays_here and not self._is_wanted()

    def _check_again(self) -> None:
        self._again = asyncio.get_running_loop().call_later(AGAIN_S, self._time_is_up)

    def _time_is_up(self) -> None:
        self._again = None
        if self._is_there():
            self._soloist.pause()
            self._check_again()
