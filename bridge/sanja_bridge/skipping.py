"""Takes Soloist to the Track that Next and Prev on the box ask for.

The box says how to skip and what it heard, and the presses add up to a goal.
Soloist gets there one command at a time: the next one is sent only once it has
reported what the last one did. So no report can be taken for that of another
skip, and wherever Soloist ends up, its place in the Context is known.

Soloist is ahead of what is heard, so it may have left the Context after the
last Track, for Autoplay. That counts as one Track further, from where it has
to be brought back: whether it can is only known by trying.
"""

import logging
from collections import deque
from dataclasses import dataclass

from .soloist import STOPPED, Soloist

log = logging.getLogger(__name__)

NEXT, RESTART, PREVIOUS = 1, 0, -1
STEPS = {"skip_next": 1, "skip_prev": -1}  # Soloist's commands

# This close to its end a Track may be over before a command arrives.
NEAR_END_MS = 3000
QUEUE_LIMIT = 10  # Soloist announces at most this many Tracks by itself


@dataclass(frozen=True)
class Place:
    index: int  # of a Track within the Context, 0 = first
    offset_ms: int = 0


class Skip:
    def __init__(self, soloist: Soloist, context: str, index: int, item: str, start: Place, ends_soon: bool,
                 is_through: bool):  # fmt: skip
        """index, item: the Track Soloist is on. start: where a press counts from if the box has heard nothing since.
        ends_soon: Soloist may go on to the next Track by itself any moment. is_through: that was the last Track, and
        Soloist may have gone on to something else already."""
        self.goal = start
        self.index = index
        self.arrived = False  # Soloist is there and only has to play
        self.failed = False
        self.steps = 0  # that have shown an effect, presses included
        self.is_outside = False  # it plays what follows the Context, or is not known to be back yet
        self._soloist = soloist
        self._context = context
        self._item = item
        self._track = item  # the last one of the Context
        self._from = start
        self._ends_soon = ends_soon
        self._presses: deque[int] = deque()  # not part of the goal yet
        self._told: Place | None = None
        self._waits_for = ""  # the command whose effect has not been reported yet
        self._offset_ms: int | None = None  # where in the Track Soloist was put; None: anywhere
        self._seeks_to = 0
        self._repeats = False  # the next Track is the same one again
        self._tried_again = False
        self._last: int | None = None  # Track of the Context; None while unknown
        self._last_is_certain = False  # as Soloist has gone past it
        self._known = index  # there are Tracks at least up to here
        now = soloist.reported
        if is_through and (now.item != item or now.item_source == "autoplay" or not now.is_in(context)):
            self._leave()
            self._item = now.item

    def press(self, step: int, heard: Place | None) -> None:
        """NEXT, RESTART or PREVIOUS. heard: what the box heard since the press before, if anything."""
        if heard:
            self.goal = self._from = heard
            self._presses.clear()
        self._presses.append(step)
        self._told = None
        self.arrived = False
        self._stepped()
        self._go_on()
        if self._presses:
            self._soloist.send("get_queue")

    def reported(self, event: str) -> None:
        """Soloist.reported has changed with an event of this type."""
        now = self._soloist.reported
        same_again = event == "track_changed" and self._waits_for == "skip_next" and self._repeats
        moved = bool(now.item) and (now.item != self._item or same_again)
        if not self.is_outside and self._leaves(moved):
            self._leave()
            self._on_another_track()
        elif moved:
            self._count()
            self._on_another_track()
        elif event == "command_result" and now.done == "seek" and self._waits_for == "seek":
            self._waits_for = ""
            self._offset_ms = self._seeks_to
            self._ends_soon = 0 < self._offset_ms and now.duration_ms - self._offset_ms <= NEAR_END_MS
            self._stepped(gets_on=self.index == self.goal.index)
        if self.is_outside and self.index == self._last and now.is_in(self._context):
            self.is_outside = False
            self._stepped()
        self._go_on()

    def overdue(self) -> None:
        """Nothing has happened for too long."""
        if self._tried_again:
            log.warning("Soloist does not carry out the skip to Track %d", self.goal.index + 1)
            self.failed = True
            return
        log.warning("Soloist is slow to skip to Track %d, trying again", self.goal.index + 1)
        self._tried_again = True
        self._soloist.send("get_state")  # it may have kept something to itself
        if self.arrived:
            self._soloist.play()
            return
        if self._presses and not self._waits_for:
            self._last = self.goal.index  # nobody says that there is more: rather stay than hear Autoplay
        self._waits_for = ""
        self._offset_ms = None
        self._go_on(learn=False)

    def new_goal(self) -> Place | None:
        """Where it goes, once after each change, as soon as that is certain."""
        if self._presses or self.goal == self._told:
            return None
        self._told = self.goal
        return self.goal

    def _stepped(self, gets_on: bool = True) -> None:
        """gets_on: not only what comes before a command that has shown no effect yet."""
        self.steps += 1
        self._tried_again = self._tried_again and not gets_on

    def _leaves(self, moved: bool) -> bool:
        """Soloist has gone on to Autoplay, or whatever follows the last Track."""
        now = self._soloist.reported
        if moved and now.item_source == "autoplay" and self._waits_for != "skip_prev":
            return True
        ends = self._ends_soon and self.index == self._last
        return ends and (not now.is_in(self._context) or (moved and now.item_source != "context"))

    def _leave(self) -> None:
        self._last = self.index
        self._last_is_certain = True
        self.index += 1
        self.is_outside = True
        if self.goal.index > self._last:
            self.goal = self._from if self._from.index == self._last else Place(self._last)

    def _count(self) -> None:
        """Soloist is on another Track, because of a command or by itself."""
        now = self._soloist.reported
        if self.is_outside and self.index > self._last:
            if now.item == self._track:
                self.index = self._last
                self._soloist.send("get_state")  # whether it is the Context's
        elif now.item_source != "queue":  # one that a Spotify app has put in between is not in the Context
            if self._waits_for in STEPS:
                self.index += STEPS[self._waits_for]
            else:
                self.index = max(0, self.index + now.steps_from(self._item))
            self._track = now.item

    def _on_another_track(self) -> None:
        now = self._soloist.reported
        self._item = now.item
        self._offset_ms = 0
        self._ends_soon = False
        self.arrived = False
        if self._waits_for != "seek":
            self._waits_for = ""
        self._stepped()
        now.upcoming_is_current = False  # also if it is the same Track again
        self._soloist.send("get_queue")

    def _go_on(self, learn: bool = True) -> None:
        if learn:
            self._learn()
        self._add_up()
        if self._waits_for or self.arrived or self.failed or (self.is_outside and self.index == self._last):
            return
        if self.index < self.goal.index and not self._ends_soon:
            now = self._soloist.reported
            if now.upcoming_is_current or self._tried_again:
                self._repeats = now.upcoming_is_current and now.next_item == self._item
                self._command("skip_next")
        elif self.index < self.goal.index or (self.index > self.goal.index and self._offset_ms != 0):
            # Otherwise the Track could end just now as well, or Soloist would
            # go back to its start only.
            self._seek(0)
        elif self.index > self.goal.index:
            self._command("skip_prev")
        elif self._presses:
            pass  # until Soloist says what comes next
        elif self._offset_ms != self.goal.offset_ms:
            self._seek(self.goal.offset_ms)
        else:
            self.arrived = True
            if self._soloist.reported.status in STOPPED:
                self._soloist.play()
            self._soloist.send("get_state")  # it may play already and have nothing to report

    def _command(self, name: str, **fields) -> None:
        self._waits_for = name
        self._soloist.send(name, **fields)

    def _seek(self, offset_ms: int) -> None:
        self._seeks_to = offset_ms
        self._command("seek", position_ms=offset_ms)

    def _learn(self) -> None:
        """How far the Context goes, from what Soloist says comes next."""
        now = self._soloist.reported
        if self._last_is_certain or not now.upcoming_is_current or self._waits_for in STEPS:
            return
        sources = [source for source in now.upcoming if source != "queue"]
        others = [source for source in sources if source != "context"]
        in_context = sources.index(others[0]) if others else len(sources)
        self._known = self.index + in_context
        self._last = self._known if others or len(now.upcoming) < QUEUE_LIMIT else None

    def _add_up(self) -> None:
        while self._presses:
            step, index = self._presses[0], self.goal.index
            if step == NEXT:
                if self._last is None and index >= self._known:
                    return
                if self._last is None or index < self._last:
                    self.goal = Place(index + 1)
            else:
                self.goal = Place(max(0, index + step))
            self._presses.popleft()
