"""What the bridge does for one Spotify Context the box asked for.

Soloist reports, the box pauses and resumes, sound is captured: all of it comes
in here, and commands to Soloist and what the box is to hear go out. No input or
output happens here and nothing waits, see context_sound.py for that; the clock
only measures how long Soloist has been silent.

Soloist is ahead of the sound it has delivered, by about a quarter of a second
that waits in PulseAudio. So a Track change or the end is known early, and its
place in the sound is counted from the Track's duration.

Soloist sometimes hangs: it claims to play, but nothing or only silence comes.
Then it is sent back once to where the silence began. If that does not help,
the silence is not passed on any more, and the box pauses after 10 s.
"""

import enum
import logging
import time
from collections import deque
from collections.abc import Callable
from dataclasses import dataclass

from .pace import SAMPLE_RATE
from .skipping import Place, Skip
from .soloist import BUFFERING, PLAYING, STOPPED, Soloist
from .sound import CHUNK_BYTES, FRAME_BYTES, Track
from .sound_pipe import PIPE_BYTES

log = logging.getLogger(__name__)

# At most this much is still to come of a Track when Soloist reports the next
# one. If the duration says more, somebody has skipped, or it is wrong.
AHEAD_MS = 500
# Soloist has stopped this close to the end of the last Track: it is through.
NEAR_END_MS = 3000
# If it starts that much before the offset the box asked for, Spotify has
# ignored where to start, which its Web API only promises for albums and
# playlists.
STARTS_ELSEWHERE_MS = 5000
# Events after which what was reported fits together again.
FOLLOWED = ("playback_state", "track_changed", "device_changed", "auth_state")
HANGS_AFTER_S = 5
# Silence counts while it is being read. In a longer time between two looks at
# the pipe the box had no room, or could not be reached.
LONGEST_LOOK_S = 1
EARLY_BYTES = SAMPLE_RATE * FRAME_BYTES  # sound kept before it is clear whether it is wanted


@dataclass(frozen=True)
class Start:
    """What the box asks for, and is about to start through the Web API."""

    context: str
    index: int
    offset_ms: int


class Phase(enum.Enum):
    WAITING = enum.auto()  # for Soloist to play the Context
    PLAYING = enum.auto()  # also while paused
    SKIPPING = enum.auto()  # until Soloist plays where the box's Next or Prev goes
    DRAINING = enum.auto()  # Soloist is through, its last sound is still coming
    OVER = enum.auto()  # the end is placed behind the last sound
    LOST = enum.auto()  # Soloist plays something else, another device plays, or Soloist was restarted


class ContextPlayback:
    def __init__(self, start: Start, soloist: Soloist, on_lost: Callable[[bool], None],
                 clock: Callable[[], float] = time.monotonic):  # fmt: skip
        """on_lost: nothing more comes, and it cannot be resumed; the box has to start the Context again. True if
        that is because somebody plays something else on the account: a takeover."""
        self.phase = Phase.WAITING
        self._start = start
        self._soloist = soloist
        self._on_lost = on_lost
        self._box_paused = False
        self._out: deque[bytes | Track] = deque()
        # What was in the pipe when Soloist went over to the Context: at most that much.
        self._old_sound = PIPE_BYTES
        self._early = b""  # captured before it was clear whether the box is to hear it

        # Silence before the first sound after a start or a pause: filled up by
        # PulseAudio until Soloist delivers, or part of the Track.
        self._begun = False  # the first sound has come
        self._skipped = 0  # bytes of silence before it
        self._left_out = 0  # bytes, of the Track being captured
        self._was_playing = False

        # Soloist claims to play, but there is nothing to hear.
        self._clock = clock
        self._looked_at = clock()  # at the pipe
        self._silent_s = 0.0
        self._sent_back = False  # since something was last heard
        self._seeking = False  # what comes now is still from before that

        # Next and Prev, see skipping.py.
        self._skip: Skip | None = None  # while SKIPPING
        self._early_presses: list[int] = []  # before the Context has begun
        self._place = Place(start.index, start.offset_ms)  # where it began, or was to
        self._lost_untold = False
        self._taken_over = False

        # Whether the box's index can be right. If not, no Track is claimed, so
        # that the box keeps the Position it has.
        self._place_known = True

        # The Track being captured, from its last marker on.
        self._item = ""
        self._index = start.index
        self._offset_ms = 0
        self._duration_ms = 0  # 0 while unknown
        self._captured = 0  # bytes since then
        self._sounded = 0  # of these, up to the last one that is not silent
        # The next Track (None: the end) comes after that many more bytes.
        self._next: tuple[int, Track | None] | None = None
        self._waited_for_next = False  # at the end of the last Track, in vain

        # What Soloist plays now is not what the box is about to start, even if
        # it is the same Context: its reports count from when it has stopped.
        self._status_before = soloist.reported.status
        self._context_before = soloist.reported.context
        self._stale = soloist.may_play
        if self._stale and soloist.reported.is_active:
            soloist.pause()

    # --- the box ----------------------------------------------------------

    def pause(self) -> None:
        self._box_paused = True
        if self.phase is Phase.PLAYING and self._soloist.may_play:
            self._soloist.pause()

    def resume(self) -> None:
        self._box_paused = False
        self._look_anew()
        if self.phase is Phase.PLAYING:
            self._soloist.play()

    def close(self) -> None:
        """The box wants nothing more of it."""
        if self.phase is Phase.SKIPPING or (self.phase is Phase.PLAYING and self._soloist.may_play):
            self._soloist.pause()
        self.phase = Phase.OVER

    def skip(self, step: int, heard: Place | None) -> None:
        """Next or Prev, for a new stream: what the old one has not taken yet is not heard any more. heard: what the
        box heard last of the old one, if anything."""
        self._out.clear()
        self._early = b""
        self._next = None
        self._box_paused = False
        if self.phase is Phase.WAITING:
            self._early_presses.append(step)
            return
        if self.phase is Phase.LOST:
            self._lost_untold = True  # the box did not know it yet
            return
        if not self._skip:
            if not self._place_known:
                self._place = Place(self._index, self._offset_ms + _ms(self._captured))
            ends_soon = self._duration_ms > 0 and self._left_ms() <= NEAR_END_MS
            self._skip = Skip(self._soloist, self._index, self._item, self._place, ends_soon)
        self.phase = Phase.SKIPPING
        self._skip.press(step, heard)
        self._skipped_on(taken_over=False)  # Soloist may have gone on by itself after the last Track

    def skip_is_overdue(self) -> None:
        """Nothing has changed about the skip for too long."""
        if self._skip:
            self._skip.overdue()
            self._skipped_on(taken_over=False)

    @property
    def skip_progress(self) -> tuple[Skip, int] | None:
        """Changes whenever a skip gets on; None if there is none."""
        return (self._skip, self._skip.steps) if self.phase is Phase.SKIPPING else None

    def _skipped_on(self, taken_over: bool) -> None:
        """taken_over: what it is if Soloist does not play the Context any more."""
        skip = self._skip
        if (goal := skip.new_goal()) and self._place_known:
            # At once, so that the box has the right Position whatever comes now.
            duration_ms = self._soloist.reported.duration_ms if goal.index == skip.index else 0
            self._out.append(Track(goal.index, goal.offset_ms, duration_ms))
        if skip.failed or not self._is_wanted():
            self._lose(taken_over and not skip.failed)

    # --- Soloist ------------------------------------------------------------

    def reported(self, event: str) -> None:
        """Soloist.reported has changed with an event of this type."""
        now = self._soloist.reported
        if now.status == PLAYING and not self._was_playing:
            self._begun = False
            self._skipped = 0
        self._was_playing = now.status == PLAYING
        if event in ("position_sync", "error") or (event == "command_result" and now.done == "seek"):
            self._seeking = False  # Soloist's answer: sound from after it follows
        if event == "disconnected":
            if self.phase in (Phase.WAITING, Phase.PLAYING, Phase.SKIPPING):
                self._lose(taken_over=False)
        elif self.phase is Phase.WAITING:
            self._check_stale(event)
            if event == "playback_state" and not self._stale and self._is_wanted() and now.status == PLAYING:
                self._begin()
        elif self.phase is Phase.SKIPPING:
            self._follow_skip(event)
        elif self.phase is Phase.PLAYING and event in FOLLOWED:
            self._follow(event)
        elif self.phase is Phase.DRAINING and now.status not in STOPPED:
            self.phase = Phase.OVER  # somebody has started something

    def _check_stale(self, event: str) -> None:
        now = self._soloist.reported
        if (
            now.status in STOPPED
            or (now.status == BUFFERING and self._status_before != BUFFERING)
            or (event == "track_changed" and self._status_before == BUFFERING)
            or not _same(now.context, self._context_before)
        ):
            self._stale = False

    def _is_wanted(self) -> bool:
        now = self._soloist.reported
        return now.is_active and _same(now.context, self._start.context)

    def _begin(self) -> None:
        now = self._soloist.reported
        self._place_known = now.position_ms > self._start.offset_ms - STARTS_ELSEWHERE_MS
        if not self._place_known:
            log.warning("the Context starts at %d s, not where it was asked to", now.position_ms // 1000)
        self._old_sound = 0
        self._item = now.item
        if self._early_presses:
            self.phase = Phase.PLAYING
            for step in self._early_presses:
                self.skip(step, None)
            return
        self._play_from(self._start.index)

    def _play_from(self, index: int) -> None:
        """Soloist plays where it was to, and the box hears it from here on."""
        now = self._soloist.reported
        self.phase = Phase.PLAYING
        log.info("playing from Track %d at %d s", index + 1, now.position_ms // 1000)
        self._index = index
        self._item = now.item
        self._place = Place(index, now.position_ms)
        self._look_anew()
        self._seeking = False
        self._mark(Track(index, now.position_ms, now.duration_ms))
        if self._early:
            early, self._early = self._early, b""
            self._begun = True
            self._pass_on(early)
        self._soloist.send("get_queue")
        if self._box_paused:
            self._soloist.pause()

    def _follow_skip(self, event: str) -> None:
        skip, was_there = self._skip, self._skip.arrived
        skip.reported(event)
        self._skipped_on(taken_over=self._soloist.reported.logged_in)
        if self.phase is not Phase.SKIPPING:
            return
        if not (was_there and skip.arrived):
            # Only sound from now on can be from there, but for what is in the pipe.
            self._early = b""
            self._old_sound = PIPE_BYTES
            self._begun = False
            self._skipped = 0
        elif event == "playback_state" and self._soloist.reported.status == PLAYING:
            self._skip = None
            self._play_from(skip.index)

    def _follow(self, event: str) -> None:
        now = self._soloist.reported
        if self._next and self._next[1] is None and now.is_active:
            # The end is certain, only its place in the sound has yet to come.
            if now.status == PLAYING and self._box_paused:
                self._soloist.pause()
            return
        # Nothing follows by itself while the box is paused.
        at_end = self._is_near_end() and not self._box_paused
        if not now.is_active or (now.context and not _same(now.context, self._start.context)):
            if now.is_active and (now.item_source == "autoplay" or at_end):
                self._end()
            elif now.status not in STOPPED or not now.is_active:
                self._lose(taken_over=now.logged_in)
            return
        if now.item and (now.item != self._item or (event == "track_changed" and self._is_repeated())):
            # Somebody may have gone to any Track in a Spotify app.
            steps = now.steps_from(self._item) if now.item != self._item else 1
            self._item = now.item
            if now.item_source == "autoplay" or (now.item_source == "queue" and at_end):
                self._index += 1  # should the box go back
                self._end()
                return
            if now.item_source == "queue":  # put there in a Spotify app, not from the Card
                self._lose(taken_over=True)
                return
            self._index = max(0, self._index + steps)
            self._place_next(Track(self._index, 0, now.duration_ms))
            self._soloist.send("get_queue")
        elif now.duration_ms and not self._duration_ms and not self._next:
            self._mark(Track(self._index, self._offset_ms + _ms(self._captured), now.duration_ms))
        if event != "playback_state":
            return
        if now.status in STOPPED and self._is_near_end() and (not self._box_paused or self._ran_out_when_paused()):
            self.phase = Phase.DRAINING
        elif now.status == PLAYING and self._box_paused:
            self._soloist.pause()

    def _is_repeated(self) -> bool:
        """The same Track twice in a row, not just reported twice."""
        return bool(self._captured and self._duration_ms) and self._left_ms() <= NEAR_END_MS

    def _is_near_end(self) -> bool:
        """At the end of the last Track."""
        upcoming = self._soloist.reported.upcoming
        return upcoming is not None and "context" not in upcoming and self._left_ms() <= NEAR_END_MS

    def _ran_out_when_paused(self) -> bool:
        position_ms = self._soloist.reported.position_ms
        return position_ms == 0 or position_ms >= self._duration_ms

    def _end(self) -> None:
        """Something else follows the last Track, which nobody is to hear."""
        log.info("the Context is over")
        self._early = b""
        self._place_next(None)

    def _lose(self, taken_over: bool) -> None:
        log.warning("Soloist does not play the Context any more%s", ": taken over" if taken_over else "")
        skipping, self.phase = self.phase is Phase.SKIPPING, Phase.LOST
        self._taken_over = taken_over
        if skipping:
            self._lost_untold = True  # the box has to know first where it was going
        else:
            self._on_lost(taken_over)

    # --- the sound ----------------------------------------------------------

    def captured(self, sound: bytes) -> bool:
        """This came out of the pipe next. False if it is of no use."""
        if self._old_sound and not self._stale and self._is_wanted() and self._is_there:
            old = min(self._old_sound, len(sound))
            self._old_sound -= old
            sound = sound[old:]
        status = self._soloist.reported.status
        silent = sound.count(0) == len(sound)
        if silent and status != PLAYING:
            return False  # PulseAudio fills up what Soloist does not deliver
        if self.phase is Phase.WAITING:
            # Soloist may deliver a little before it says that it plays.
            if sound and not self._stale and self._is_wanted() and status == BUFFERING:
                self._early = (self._early + sound)[:EARLY_BYTES]
                return True
        elif self.phase is Phase.SKIPPING:
            if self._is_there and sound and not silent:
                self._early = (self._early + sound)[:EARLY_BYTES]
                return True
        elif self.phase in (Phase.PLAYING, Phase.DRAINING):
            if self.phase is Phase.PLAYING:
                self._look(silent)
            if self._seeking or self.phase is Phase.OVER:
                return False
            if silent and self._sent_back:
                self._left_out += len(sound)
                return False
            if silent and not self._begun and self._skipped < EARLY_BYTES:
                self._skipped += len(sound)
                self._left_out += len(sound)
                return False
            self._begun = True
            self._pass_on(sound)
            return True
        return False

    def pipe_is_empty(self) -> None:
        """All sound so far has been captured."""
        if not self._stale and self._is_wanted() and self._is_there:
            self._old_sound = 0

    def pipe_stayed_empty(self) -> None:
        """Nothing has come for a moment, not even silence."""
        if self.phase is Phase.PLAYING and self._soloist.reported.status == PLAYING:
            self._look(silent=True)

    def nothing_captured(self) -> None:
        """Nothing but silence has come for a while."""
        if self.phase is Phase.DRAINING:
            self.phase = Phase.OVER

    def take(self) -> bytes | Track | None:
        """What the box is to hear next; None if there is nothing now."""
        if self._out:
            return self._out.popleft()
        if self._lost_untold:
            self._lost_untold = False
            self._on_lost(self._taken_over)
        return None

    @property
    def waiting_bytes(self) -> int:
        """Sound that take() has not returned yet."""
        return sum(len(item) for item in self._out if isinstance(item, bytes))

    @property
    def wants_soloist(self) -> bool:
        """Whether Soloist may play. While WAITING whatever it plays: the wanted Context may be starting already,
        and a pause would hit that."""
        return self.phase in (Phase.WAITING, Phase.PLAYING, Phase.SKIPPING)

    @property
    def must_capture(self) -> bool:
        """Whether sound has to be taken although the box has no room: Soloist only starts once it is."""
        return self.phase in (Phase.WAITING, Phase.SKIPPING) or (
            self.phase is Phase.PLAYING and self._soloist.reported.status == BUFFERING
        )

    def _look(self, silent: bool) -> None:
        """Notices when Soloist hangs."""
        now = self._clock()
        since_s = min(now - self._looked_at, LONGEST_LOOK_S)
        self._looked_at = now
        if not silent:
            self._silent_s = 0
            self._sent_back = self._sent_back and self._seeking
        elif not self._box_paused:
            self._silent_s += since_s
            if self._silent_s >= HANGS_AFTER_S and not self._sent_back:
                self._send_back()

    def _look_anew(self) -> None:
        self._looked_at = self._clock()
        self._silent_s = 0.0
        self._sent_back = False

    def _send_back(self) -> None:
        """To where something was last heard, so that nothing is lost or heard twice."""
        if self._next:  # Soloist is there already, and the rest before it does not come
            self._arrive(self._next[1])
            if self.phase is Phase.OVER:
                return
        if self._early:
            self._put(self._early)
            self._early = b""
        place_ms = self._offset_ms + _ms(self._sounded)
        log.warning("Soloist is silent although it says that it plays: again from %d ms", place_ms)
        self._sent_back = self._seeking = True
        self._soloist.send("seek", position_ms=place_ms)
        self._mark(Track(self._index, place_ms, self._duration_ms))

    @property
    def _is_there(self) -> bool:
        """Soloist is not on its way to another Track."""
        return not self._skip or self._skip.arrived

    def _pass_on(self, sound: bytes) -> None:
        if self._next:
            left, track = self._next
            self._put(sound[:left])
            if len(sound) < left:
                self._next = (left - len(sound), track)
                return
            self._arrive(track)
            sound = sound[left:]
            if track is None:
                return
        if self._something_else_follows():
            left = max(0, _bytes(self._left_at_least_ms()))
            self._put(sound[:left])
            self._early += sound[left:]
            if len(self._early) < EARLY_BYTES:
                return
            # It goes on: the duration was wrong.
            self._waited_for_next = True
            sound, self._early = self._early, b""
        self._put(sound)

    def _something_else_follows(self) -> bool:
        """What comes after the Track's duration has to wait until Soloist says what it is."""
        upcoming = self._soloist.reported.upcoming
        return (
            bool(upcoming)
            and upcoming[0] in ("autoplay", "queue")
            and not self._waited_for_next
            and self._duration_ms > 0
        )

    def _place_next(self, track: Track | None) -> None:
        if self._next:  # the one before was hardly there
            self._arrive(self._next[1])
        if self._early:
            self._put(self._early)
            self._early = b""
        left_ms = 0
        if self._duration_ms:
            left_ms = self._left_ms() if track else self._left_at_least_ms()
        left = _bytes(left_ms) if 0 < left_ms <= AHEAD_MS else 0
        if left:
            self._next = (left, track)
        else:
            self._arrive(track)

    def _arrive(self, track: Track | None) -> None:
        self._next = None
        if track is None:
            self.phase = Phase.OVER
            self._soloist.pause()  # not before: it would keep back the last sound
        else:
            self._mark(track)

    def _mark(self, track: Track) -> None:
        self._offset_ms = track.offset_ms
        self._duration_ms = track.duration_ms
        self._captured = 0
        self._sounded = 0
        self._left_out = 0
        self._waited_for_next = False
        if self._place_known:
            self._out.append(track)

    def _put(self, sound: bytes) -> None:
        if sounding := len(sound.rstrip(b"\0")):
            self._sounded = self._captured + sounding + -sounding % FRAME_BYTES
        self._captured += len(sound)
        for at in range(0, len(sound), CHUNK_BYTES):
            self._out.append(sound[at : at + CHUNK_BYTES])

    def _left_ms(self) -> int:
        """Of the current Track, by its duration; not positive if that is unknown."""
        return self._duration_ms - self._offset_ms - _ms(self._captured)

    def _left_at_least_ms(self) -> int:
        """If the silence that was left out belonged to the Track. For the end: rather lose a bit of the last
        Track than hear Autoplay."""
        return self._left_ms() - _ms(self._left_out)


def _same(context: str, other: str) -> bool:
    """Whether two URIs mean the same Context; a playlist's may name its owner too."""
    return context.split(":")[-2:] == other.split(":")[-2:]


def _ms(bytes: int) -> int:
    return bytes // FRAME_BYTES * 1000 // SAMPLE_RATE


def _bytes(ms: int) -> int:
    return ms * SAMPLE_RATE // 1000 * FRAME_BYTES
