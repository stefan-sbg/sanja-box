"""Soloist's WebSocket API: what it reports and the commands to it.

Spotify's Soloist plays on this device and offers the API on the loopback
address (https://developer.spotify.com/documentation/soloist).
"""

import asyncio
import json
import logging
from collections.abc import Callable
from dataclasses import dataclass, field

from websockets.asyncio.client import ClientConnection, connect
from websockets.exceptions import WebSocketException

log = logging.getLogger(__name__)

RETRY_S = 1

PLAYING = "playing"
BUFFERING = "buffering"
STOPPED = ("paused", "idle")
FULL_VOLUME = 100


@dataclass
class Reported:
    """What Soloist has reported so far, put together from its events."""

    logged_in: bool = False
    is_active: bool = False  # as the account's Spotify Connect device; another one plays otherwise
    status: str = ""  # playing, buffering, paused or idle; empty while unknown
    context: str = ""
    item: str = ""  # the Track or episode
    duration_ms: int = 0  # 0 while unknown
    position_ms: int = 0
    # Where what comes next is from ("context", "queue" or "autoplay"), next
    # first; None while unknown.
    upcoming: list[str] | None = None
    upcoming_is_current: bool = False  # reported since the Track last changed
    next_item: str = ""
    done: str = ""  # the last command it says it has carried out
    volume: int = FULL_VOLUME  # as the Spotify apps show it
    # The Context's Tracks around the current one, nearest first, as the queue
    # was last reported: before or after the current Track was.
    _next: list[str] = field(default_factory=list)
    _previous: list[str] = field(default_factory=list)
    _sources: dict[str, str] = field(default_factory=dict)  # of the Tracks seen in the queue lately

    def update(self, event: dict) -> None:
        """Takes over what an event says; what it lacks stays as it was."""
        self.logged_in = _get(event, bool, self.logged_in, "logged_in")
        self.is_active = _get(event, bool, self.is_active, "is_active")
        self.status = _get(event, str, self.status, "status")
        before = (self.context, self.item)
        self.context = _get(event, str, self.context, "context", "uri")
        self.position_ms = _get(event, int, self.position_ms, "position", "position_ms")
        self.volume = _get(event, int, self.volume, "volume")
        if (item := _get(event, str, None, "item", "uri")) is not None:
            known = self.duration_ms if item == self.item else 0
            self.item = item
            self.duration_ms = _get(event, int, known, "item", "decorations", "playback", "duration_ms")
        if (self.context, self.item) != before:
            self.upcoming_is_current = False
        if event.get("type") == "command_result":
            self.done = _get(event, str, "", "command")
        if event.get("type") == "queue_changed":
            entries = [entry for entry in _get(event, list, [], "upcoming") if isinstance(entry, dict)]
            self.upcoming = [_get(entry, str, "", "source") for entry in entries]
            self.upcoming_is_current = True
            self.next_item = _get(entries[0], str, "", "item", "uri") if entries else ""
            self._next = _tracks_of_context(entries)
            self._previous = _tracks_of_context(_get(event, list, [], "previous"))
            # The queue may be reported before or after the Track that leaves it.
            former = dict(list(self._sources.items())[-20:])
            self._sources = former | {
                _get(entry, str, "", "item", "uri"): source for entry, source in zip(entries, self.upcoming)
            }

    def is_in(self, context: str) -> bool:
        """Whether it plays this Context; a playlist's URI may name its owner too."""
        return self.context.split(":")[-2:] == context.split(":")[-2:]

    @property
    def item_source(self) -> str:
        """Where the current Track is from, as the queue had it; empty if unknown."""
        return self._sources.get(self.item, "")

    def steps_from(self, former: str) -> int:
        """How far the current Track is behind this former one in the Context, negative if before it; 1 if unknown."""
        if self._next[:1] == [self.item] or self._previous[:1] == [former]:
            return 1  # it may be there before, too
        for track, behind, before in ((self.item, self._next, self._previous), (former, self._previous, self._next)):
            if track in behind:
                return behind.index(track) + 1
            if track in before:
                return -before.index(track) - 1
        return 1


def _tracks_of_context(entries: list) -> list[str]:
    return [_get(entry, str, "", "item", "uri") for entry in entries if _get(entry, str, "", "source") == "context"]


def _get(value, kind: type, default, *path: str):
    """The field at this path if it is there and of this kind. Numbers become whole ones."""
    for name in path:
        value = value.get(name) if isinstance(value, dict) else None
    if kind is int and isinstance(value, float):
        value = round(value)
    return value if isinstance(value, kind) and (kind is bool or not isinstance(value, bool)) else default


class Soloist:
    """Stays connected to Soloist, which may start later and be restarted at any time."""

    def __init__(self, url: str):
        self.reported = Reported()
        self.on_report: Callable[[str], None] = lambda type: None  # after each event, with its type
        self._url = url
        self._asked = ""  # the last of play and pause that has shown no effect yet
        self._commands: asyncio.Queue[str] | None = None  # None while not connected

    @property
    def may_play(self) -> bool:
        """It plays, or will because it was asked to."""
        return self.reported.status in (PLAYING, BUFFERING) or self._asked == "play"

    @property
    def plays_here(self) -> bool:
        """It says that it plays, and not that another device does."""
        return self.reported.is_active and self.reported.status in (PLAYING, BUFFERING)

    @property
    def is_pausing(self) -> bool:
        """It was asked to pause and has not said yet that it did."""
        return self._asked == "pause"

    def pause(self) -> None:
        self.send("pause")
        self._asked = "pause"

    def play(self) -> None:
        """Goes on where it was paused."""
        self.send("play")
        self._asked = "play"

    def send(self, command: str, **fields) -> None:
        """Sends a command; nothing happens while Soloist is not there."""
        if self._commands:
            self._commands.put_nowait(json.dumps({"type": "command", "command": command, **fields}))

    async def run(self) -> None:
        reachable = True
        while True:
            try:
                # Without pings: a connection on this device breaks when
                # Soloist ends, and nobody says that it answers them.
                async with connect(self._url, proxy=None, compression=None, ping_interval=None) as socket:
                    log.info("connected to Soloist")
                    reachable = True
                    await self._talk(socket)
            except (OSError, TimeoutError, WebSocketException) as error:
                if reachable:  # once, not every second
                    log.warning("no connection to Soloist: %s", error)
                reachable = False
            finally:
                self._commands = None
                self._asked = ""
            self.reported = Reported()
            self.on_report("disconnected")
            await asyncio.sleep(RETRY_S)

    async def _talk(self, socket: ClientConnection) -> None:
        self._commands = asyncio.Queue()
        sending = asyncio.create_task(self._send_commands(socket, self._commands))
        try:
            async for text in socket:
                self._handle(text)
        finally:
            sending.cancel()

    @staticmethod
    async def _send_commands(socket: ClientConnection, commands: asyncio.Queue[str]) -> None:
        try:
            while True:
                await socket.send(await commands.get())
        except WebSocketException:
            pass  # the connection is over, which its reader notices too

    def _handle(self, text: str | bytes) -> None:
        try:
            event = json.loads(text)
        except (ValueError, RecursionError):
            event = None
        if not isinstance(event, dict):
            log.warning("Soloist sent something that is not an event")
            return
        type = event.get("type")
        if type == "error":
            log.warning("Soloist: %s", event.get("message"))
            self.on_report("error")
            return
        self.reported.update(event)
        if "status" in event and (self.reported.status in STOPPED) == (self._asked == "pause"):
            self._asked = ""
        self.on_report(str(type))
