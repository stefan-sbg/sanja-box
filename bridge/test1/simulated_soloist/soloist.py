"""The simulated Soloist: its WebSocket API and its sound, without Spotify.

Events, fields and their order follow Spotify's published WebSocket API and
public notes about Soloist 2.0. What Test 1 records on the Raspberry Pi goes
back into this file.
"""

import asyncio
import json
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field

from websockets.asyncio.server import broadcast, serve
from websockets.exceptions import ConnectionClosed

from .library import AUTOPLAY, LIBRARY, Track
from .sound import RATE

CHUNK_FRAMES = 1024
AUTOPLAY_CONTEXT = "spotify:station:autoplay"


@dataclass
class Behaviour:
    """How this Soloist behaves; the defaults are a healthy one."""

    # "ok", "denied" (session_access_denied) or "never" (nobody picks it)
    pairing: str = "ok"
    pairing_s: float = 0.5
    keeps_login: bool = True
    expired: bool = False
    autoplay: bool = True
    loading_s: float = 0.2
    # Counted from 1 over the life of the process:
    stuck_skips: list[int] = field(default_factory=list)
    silent_track_ends: list[int] = field(default_factory=list)
    # [[seconds of sound played so far, seconds without new sound], ...]
    stalls: list[list[float]] = field(default_factory=list)
    # Context kinds for which the Track and offset of a start are ignored
    ignores_offset: list[str] = field(default_factory=list)
    # Autoplay is reported as a Context of its own
    autoplay_is_a_context: bool = False
    # Reports another URI than the one that was started
    renames_context: bool = False


class SimulatedSoloist:
    def __init__(self, device_name: str, sound, behaviour: Behaviour | None = None, library=None):
        self.device_name = device_name
        self.behaviour = behaviour or Behaviour()
        self.library: dict[str, list[Track]] = library or LIBRARY
        self.logged_in = True
        self.is_active = False
        self.port = 0
        self._sound = sound
        # One worker: writing and flushing must not overtake each other.
        self._worker = ThreadPoolExecutor(1)
        self._server = None
        self._closed = False
        self._pump: asyncio.Task | None = None
        self._status = "idle"
        self.statuses: list[str] = []  # all so far, also those too short to be seen
        self._context = ""
        self._queue: list[tuple[Track, str]] = []
        self._index = 0
        self._position_ms = 0.0
        self._volume = 100
        self._options = {"shuffle": False, "repeat": "off", "playback_speed": 1.0, "modes": {}}
        self._skips = 0
        self._ends = 0
        self._stalls = sorted(self.behaviour.stalls)
        self._played_s = 0.0
        self._mute_track = False

    # --- life -------------------------------------------------------------

    async def serve(self, host: str, port: int) -> None:
        self._server = await serve(self._client, host, port)
        self.port = self._server.sockets[0].getsockname()[1]

    async def close(self) -> None:
        if self._closed:
            return
        self._closed = True
        await self._halt()
        if self._server:
            self._server.close()
            await self._server.wait_closed()
        self._worker.shutdown()

    async def log_in(self) -> None:
        self.logged_in = True
        self._send(self._auth_state())

    # --- what others do to it ---------------------------------------------

    async def start(self, context: str, index: int = 0, position_ms: int = 0) -> None:
        """What a start through the Web API or a Spotify app causes."""
        if context.split(":")[1] in self.behaviour.ignores_offset:
            index = position_ms = 0
        tracks = self.library[context]
        await self._halt()
        self._context = "spotify:list:renamed" if self.behaviour.renames_context else context
        self._queue = [(track, "context") for track in tracks]
        if self.behaviour.autoplay:
            self._queue += [(track, "autoplay") for track in AUTOPLAY]
        if not self.is_active:
            self.is_active = True
            self._send(self._device_changed())
        self._send({"type": "context_changed", "context": self._entity(self._context, "")})
        await self._load(index, position_ms)

    async def take_over(self) -> None:
        """Another device of the account starts to play."""
        await self._halt()
        self.is_active = False
        self._set_status("paused")
        self._send(self._device_changed())

    async def press(self, command: str, **fields) -> None:
        """Somebody uses the controls in a Spotify app: play, pause, skip_next, set_volume, ..."""
        await getattr(self, f"_do_{command}")(fields)

    @property
    def volume(self) -> int:
        return self._volume

    @property
    def current(self) -> Track | None:
        """What it plays or has paused."""
        return self._queue[self._index][0] if self._queue else None

    @property
    def _current_context(self) -> str:
        in_autoplay = self._queue and self._queue[self._index][1] == "autoplay"
        return AUTOPLAY_CONTEXT if in_autoplay and self.behaviour.autoplay_is_a_context else self._context

    @property
    def status(self) -> str:
        return self._status

    # --- playing ------------------------------------------------------------

    async def _load(self, index: int, position_ms: float, stuck: bool = False) -> None:
        await self._halt()
        self._index = index
        self._position_ms = position_ms
        self._mute_track = False
        self._send({"type": "track_changed", "item": self._item()})
        self._send(self._queue_changed(10))
        self._set_status("buffering")
        if not stuck:
            self._pump = asyncio.create_task(self._play(self.behaviour.loading_s))

    async def _play(self, loading_s: float) -> None:
        await asyncio.sleep(loading_s)
        self._set_status("playing")
        while True:
            if self._stalls and self._played_s >= self._stalls[0][0]:
                await asyncio.sleep(self._stalls.pop(0)[1])
            await self._write(CHUNK_FRAMES)
            self._position_ms += CHUNK_FRAMES / RATE * 1000
            self._played_s += CHUNK_FRAMES / RATE
            if self._position_ms >= self._queue[self._index][0].duration_ms and not await self._next_track():
                return

    async def _next_track(self) -> bool:
        """The natural end of a Track: the next one follows without a pause."""
        self._ends += 1
        if self._index + 1 >= len(self._queue):
            self._position_ms = 0
            self._set_status("paused")
            await self._in_worker(self._sound.close)
            self._pump = None
            return False
        self._index += 1
        self._position_ms = 0
        self._mute_track = self._ends in self.behaviour.silent_track_ends
        self._send({"type": "track_changed", "item": self._item()})
        self._send(self._queue_changed(10))
        self._send(self._position_sync())
        self._send(self._playback_state())
        return True

    async def _write(self, frames: int) -> None:
        await self._in_worker(self._sound.write, frames, self._mute_track)

    async def _in_worker(self, function, *arguments) -> None:
        await asyncio.get_running_loop().run_in_executor(self._worker, function, *arguments)

    async def _halt(self) -> None:
        if self._pump:
            self._pump.cancel()
            await asyncio.gather(self._pump, return_exceptions=True)
            self._pump = None
        if hasattr(self._sound, "pause"):
            self._sound.pause()  # a write may be waiting for room
        await self._in_worker(self._sound.flush)

    # --- commands -----------------------------------------------------------

    async def _client(self, socket) -> None:
        await socket.send(json.dumps(self._auth_state()))
        if self.logged_in:
            await socket.send(json.dumps(self._playback_state()))
        try:
            async for text in socket:
                for answer in await self._answer(text):
                    await socket.send(json.dumps(answer))
        except ConnectionClosed:
            pass

    async def _answer(self, text: str) -> list[dict]:
        def error(message: str) -> list[dict]:
            return [{"type": "error", "message": message}]

        try:
            message = json.loads(text)
            name = message["command"]
            if message["type"] == "simulation":
                return await self._simulate(name, message)
            if message["type"] != "command":
                return error("unknown message type")
            if name == "get_auth_state":
                return [self._auth_state()]
            if not self.logged_in:
                return error("command requires authentication")
            if name == "get_state":
                return [self._playback_state()]
            if name == "get_queue":
                return [self._queue_changed(message.get("limit") or None)]
            handler = getattr(self, f"_do_{name}", None)
            if handler is None:
                return error(f"unknown command: {name}")
            await handler(message)
        except (ValueError, KeyError, TypeError):
            return error("invalid JSON or missing required fields")
        return [{"type": "command_result", "command": name}]

    async def _simulate(self, name: str, message: dict) -> list[dict]:
        """Not part of Soloist's API: how the simulated Web API reaches it."""
        if name == "start":
            await self.start(message["context"], message["index"], message["position_ms"])
        elif name == "take_over":
            await self.take_over()
        return [{"type": "simulation_result", "command": name}]

    async def _do_play(self, message: dict) -> None:
        if uri := message.get("uri"):
            await self.start(uri)
        elif self._pump is None and self._queue:
            self._set_status("buffering")
            self._pump = asyncio.create_task(self._play(0.02))

    async def _do_pause(self, message: dict) -> None:
        if hasattr(self._sound, "pause"):
            # Kept for later, as the real one's corked stream should. Not in
            # the worker: a write may be waiting there for room.
            self._sound.pause()
            if self._pump:
                self._pump.cancel()
                await asyncio.gather(self._pump, return_exceptions=True)
                self._pump = None
        else:
            await self._halt()
        self._set_status("paused")

    async def _do_skip_next(self, message: dict) -> None:
        if self._index + 1 < len(self._queue):
            self._skips += 1
            await self._load(self._index + 1, 0, stuck=self._skips in self.behaviour.stuck_skips)

    async def _do_skip_prev(self, message: dict) -> None:
        restart = self._position_ms > 3000 or self._index == 0
        await self._load(self._index if restart else self._index - 1, 0)

    async def _do_seek(self, message: dict) -> None:
        position = int(message["position_ms"])
        playing = self._pump is not None
        await self._halt()
        self._position_ms = position
        self._mute_track = False
        self._send(self._position_sync())
        if playing:
            self._set_status("buffering")
            self._pump = asyncio.create_task(self._play(self.behaviour.loading_s))

    async def _do_set_volume(self, message: dict) -> None:
        self._volume = int(message["volume"])
        self._send({"type": "volume_changed", "volume": self._volume})

    async def _do_set_shuffle(self, message: dict) -> None:
        self._options["shuffle"] = bool(message["enabled"])
        self._send({"type": "options_changed", "options": self._options})

    async def _do_set_repeat_context(self, message: dict) -> None:
        self._options["repeat"] = "context" if message["enabled"] else "off"
        self._send({"type": "options_changed", "options": self._options})

    async def _do_activate(self, message: dict) -> None:
        self.is_active = True
        self._send(self._device_changed())

    async def _do_deactivate(self, message: dict) -> None:
        await self.take_over()

    # --- events -------------------------------------------------------------

    def _send(self, event: dict) -> None:
        if self._server:
            broadcast(self._server.connections, json.dumps(event))

    def _set_status(self, status: str) -> None:
        self._status = status
        self.statuses.append(status)
        self._send({"type": "playback_changed", "status": status})
        self._send(self._position_sync())
        self._send(self._playback_state())

    def _auth_state(self) -> dict:
        return {
            "type": "auth_state",
            "logged_in": self.logged_in,
            "is_active": self.is_active,
            "device_name": self.device_name,
        }

    def _device_changed(self) -> dict:
        return {"type": "device_changed", "is_active": self.is_active, "device_name": self.device_name}

    def _position(self) -> dict:
        return {
            "position_ms": int(self._position_ms),
            "timestamp_ms": int(time.time() * 1000),
            "speed": 1.0 if self._status == "playing" else 0.0,
        }

    def _position_sync(self) -> dict:
        return {"type": "position_sync", "position": self._position()}

    def _entity(self, uri: str, name: str, duration_ms: int | None = None) -> dict:
        decorations: dict = {"identity": {"name": name}} if name else {}
        if duration_ms is not None:
            decorations["playback"] = {"duration_ms": duration_ms, "content_ratings": []}
        return {"uri": uri, "entity_type": uri.split(":")[1] if uri else "", "decorations": decorations}

    def _item(self, index: int | None = None) -> dict:
        if not self._queue:
            return self._entity("", "")
        track, _ = self._queue[self._index if index is None else index]
        return self._entity(track.uri, track.name, track.duration_ms)

    def _entry(self, index: int) -> dict:
        track, source = self._queue[index]
        return {"uid": track.uri, "source": source, "item": self._item(index)}

    def _queue_changed(self, limit: int | None) -> dict:
        previous = [self._entry(index) for index in reversed(range(self._index))]
        upcoming = [self._entry(index) for index in range(self._index + 1, len(self._queue))]
        return {"type": "queue_changed", "previous": previous[:limit], "upcoming": upcoming[:limit]}

    def _playback_state(self) -> dict:
        return {
            "type": "playback_state",
            "status": self._status,
            "audio_quality": {"tier": "very_high", "source_bit_depth": None},
            "item": self._item(),
            "context": self._entity(self._current_context, ""),
            "position": self._position(),
            "volume": self._volume,
            "is_active": self.is_active,
            "options": self._options,
            "available_actions": {("pause" if self._status == "playing" else "play"): {}, "seek": {}, "skip_next": {}},
        }
