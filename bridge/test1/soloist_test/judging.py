"""Tells gaps and stalls from the silence that belongs to the music."""

from collections.abc import Sequence
from dataclasses import dataclass, field

from .meter import NoData, Silence

STALL_S = 5.0  # the bridge's own rule for a Soloist that hangs
CHANGE_S = 3.0  # around a track change, silence belongs to the change
SETTLING_S = 2.0
PAUSE_S = 0.3
UNCLEAR_S = 0.5
REST_S = 1.0  # less than this next to an own start is part of it

# (time.monotonic(), "track" | "status" | "restart", the new status)
Event = tuple[float, str, str]


@dataclass(frozen=True)
class Stretch:
    began: float
    seconds: float

    @property
    def ended(self) -> float:
        return self.began + self.seconds

    def meets(self, began: float, ended: float) -> bool:
        return self.began <= ended and self.ended >= began


@dataclass
class Verdict:
    gaps: list[Stretch] = field(default_factory=list)
    stalls: list[Stretch] = field(default_factory=list)
    unclear: list[Stretch] = field(default_factory=list)
    changes: list[float] = field(default_factory=list)  # silence at track changes


def judge(events: Sequence[Event], silences: Sequence[Silence], missing: Sequence[NoData], until: float) -> Verdict:
    own, waiting = _unplayed(events, until)
    changes = [at for at, kind, _ in events if kind == "track"]
    verdict = Verdict()
    stalls: list[Stretch] = []

    def not_ours(stretch: Stretch) -> list[Stretch]:
        """What is left of it outside the script's own starts."""
        whole = stretch
        for began, ended in own:
            if stretch.began >= began and stretch.ended <= ended:
                return []
            if stretch.began < began < stretch.ended:
                stretch = Stretch(stretch.began, began - stretch.began)
            elif began <= stretch.began < ended:
                stretch = Stretch(ended, stretch.ended - ended)
        return [stretch] if stretch == whole or stretch.seconds >= REST_S else []

    def at_change(stretch: Stretch) -> bool:
        return any(stretch.meets(at - CHANGE_S, at + CHANGE_S) for at in changes)

    for pause in waiting:
        for stretch in not_ours(pause):
            if stretch.seconds >= STALL_S or (stretch.seconds >= PAUSE_S and not at_change(stretch)):
                stalls.append(stretch)
    quiets = [
        (quiet, left)
        for quiet in (*silences, *missing)
        for left in not_ours(Stretch(quiet.began, quiet.seconds))
    ]
    for quiet, stretch in quiets:
        if stretch.seconds >= STALL_S:
            stalls.append(stretch)
        elif at_change(stretch):
            verdict.changes.append(stretch.seconds)
        elif any(stretch.meets(pause.began, pause.ended) for pause in waiting):
            continue  # counted as that pause
        elif isinstance(quiet, NoData) or quiet.abrupt:
            verdict.gaps.append(stretch)
        elif stretch.seconds >= UNCLEAR_S:
            verdict.unclear.append(stretch)

    for stall in sorted(stalls, key=lambda stretch: stretch.began):
        if verdict.stalls and stall.meets(verdict.stalls[-1].began, verdict.stalls[-1].ended):
            last = verdict.stalls[-1]
            verdict.stalls[-1] = Stretch(last.began, max(last.ended, stall.ended) - last.began)
        else:
            verdict.stalls.append(stall)
    return verdict


def _unplayed(events: Sequence[Event], until: float) -> tuple[list[tuple[float, float]], list[Stretch]]:
    """The times after the script's own starts, and every pause of Soloist."""
    own: list[tuple[float, float]] = []
    waiting: list[Stretch] = []
    starting: float | None = float("-inf")
    paused: float | None = None
    for at, kind, status in events:
        if kind == "restart":
            starting = at if starting is None else starting
        elif kind == "status" and status == "playing":
            if paused is not None:
                waiting.append(Stretch(paused, at - paused))
                paused = None
            if starting is not None:
                own.append((starting, at + SETTLING_S))
                starting = None
        elif kind == "status" and paused is None and starting != float("-inf"):
            paused = at
    if paused is not None:
        waiting.append(Stretch(paused, until - paused))
    if starting is not None:
        own.append((starting, until))
    return own, waiting
