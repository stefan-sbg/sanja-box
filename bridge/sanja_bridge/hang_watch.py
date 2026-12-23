"""Notices when Soloist hangs: it says that it plays, but nothing or only silence comes.

It is sent back once then; whether that helped shows in the sound after it.
"""

from collections.abc import Callable

HANGS_AFTER_S = 5
# Silence counts while it is being read. In a longer time between two looks at
# the pipe the box had no room, or could not be reached.
LONGEST_LOOK_S = 1


class HangWatch:
    def __init__(self, clock: Callable[[], float]):
        self._clock = clock
        self._looked_at = clock()  # at the pipe
        self._silent_s = 0.0
        self.was_sent_back = False  # since something was last heard
        self.is_seeking = False  # what comes now is still from before that

    def look(self, silent: bool, box_paused: bool) -> bool:
        """At what the pipe holds while Soloist plays. True if Soloist has to be sent back now."""
        now = self._clock()
        since_s = min(now - self._looked_at, LONGEST_LOOK_S)
        self._looked_at = now
        if not silent:
            self._silent_s = 0
            self.was_sent_back = self.was_sent_back and self.is_seeking
        elif not box_paused:
            self._silent_s += since_s
            return self._silent_s >= HANGS_AFTER_S and not self.was_sent_back
        return False

    def look_anew(self) -> None:
        self._looked_at = self._clock()
        self._silent_s = 0.0
        self.was_sent_back = False

    def sent_back(self) -> None:
        self.was_sent_back = self.is_seeking = True

    def seek_answered(self) -> None:
        """Sound from after it follows."""
        self.is_seeking = False
