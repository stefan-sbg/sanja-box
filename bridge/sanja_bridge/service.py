"""The Spotify Bridge's service: the box connects to it over the link (docs/bridge-link.md)."""

import asyncio
import hmac
import ipaddress
import logging
import math
import os
import re
import socket
import time
from collections.abc import Callable
from dataclasses import dataclass

from . import link
from .attempts import Attempts
from .context_playback import Start
from .context_sound import ContextSound
from .pace import Pace
from .playing import Playing
from .reports import Reports
from .skipping import NEXT, PREVIOUS, RESTART, Place
from .soloist import FULL_VOLUME, Soloist
from .sound import SoundSource, Stream
from .sound_pipe import SoundPipe
from .tone import tone
from .uninvited import Uninvited

log = logging.getLogger(__name__)

# Sound the kernel holds for the box. More only delays a new stream, which has
# to wait until the old one has gone through. About 0.4 s, far more than the
# box's TCP window.
SEND_BUFFER_BYTES = 64 * 1024

SKIPS = {"next": NEXT, "previous": PREVIOUS, "restart": RESTART}
CONTEXT_URI = re.compile(r"spotify:(playlist|album|show):[A-Za-z0-9]{22}")


@dataclass(frozen=True)
class Limits:
    handshake_s: float = 5  # until a connection must be authenticated
    waiting: int = 8  # connections that are not authenticated yet
    heartbeat_s: float = 5
    silence_s: float = 15  # without anything from the box until it is given up


class Refusal(Exception):
    def __init__(self, reason: int, text: str, retry_after_s: int = 0):
        super().__init__(text)
        self.answer = link.refused(reason, retry_after_s)


def is_home_address(address: str) -> bool:
    try:
        ip = ipaddress.ip_address(address)
    except ValueError:
        return False
    return ip.is_private or ip.is_link_local or ip.is_loopback


def _start_of(message: dict) -> Start:
    context, index, offset_ms = (message.get(name) for name in ("context", "index", "offsetMs"))
    if not isinstance(context, str) or not CONTEXT_URI.fullmatch(context):
        raise link.LinkError("no Spotify Context to play")
    if not all(type(number) is int and number >= 0 for number in (index, offset_ms)):
        raise link.LinkError("no Position to play from")
    return Start(context, index, offset_ms)


def _skip_of(message: dict) -> tuple[int, Place | None]:
    step, index, offset_ms = (message.get(name) for name in ("to", "heardIndex", "heardMs"))
    if not isinstance(step, str) or step not in SKIPS:
        raise link.LinkError("no way to skip")
    if index is None and offset_ms is None:
        return SKIPS[step], None
    if not all(type(number) is int and number >= 0 for number in (index, offset_ms)):
        raise link.LinkError("no Position to skip from")
    return SKIPS[step], Place(index, offset_ms)


class Service:
    """Serves exactly one box: a new authenticated connection replaces the old one."""

    def __init__(
        self,
        code: str,
        limits: Limits = Limits(),
        clock: Callable[[], float] = time.monotonic,
        tone: Callable[[], SoundSource] = tone,
        pace: Pace = Pace(),
        soloist: Soloist | None = None,
        pipe: SoundPipe | None = None,
    ):
        """Without Soloist and the pipe with its sound there is only the test tone."""
        self._code = code
        self._limits = limits
        self._clock = clock
        self._attempts = Attempts()
        self._waiting: list[asyncio.StreamWriter] = []  # not authenticated yet, oldest first
        self._box: asyncio.StreamWriter | None = None  # the authenticated connection
        self._spotify_logged_in = False
        self._soloist_days_left: int | None = None
        self.playing = Playing()  # every stream to the box counts
        self._tone = tone
        self._pace = pace
        self._stream: Stream | None = None  # the box's latest; it may have ended
        self._context: ContextSound | None = None  # what the stream carries, unless it is the tone
        self._soloist = soloist
        self._pipe = pipe
        self._volume = FULL_VOLUME  # as Soloist reported it last
        self._uninvited = Uninvited(soloist, self._wants_soloist) if soloist else None
        self._running: list[asyncio.Task] = []
        self._reports = Reports()

    async def start(self, host: str, port: int) -> None:
        if self._soloist and self._pipe:
            self._soloist.on_report = self._soloist_reported
            self._running = [asyncio.create_task(self._pipe.keep_open()), asyncio.create_task(self._soloist.run())]
        self._server = await asyncio.start_server(self._serve, host, port)

    @property
    def port(self) -> int:
        return self._server.sockets[0].getsockname()[1]

    async def stop(self) -> None:
        self._server.close()
        if self._uninvited:
            self._uninvited.stop()
        for task in self._running:
            task.cancel()
        await asyncio.gather(*self._running, return_exceptions=True)
        for writer in [*self._waiting, self._box]:
            if writer:
                writer.transport.abort()

    def set_spotify_logged_in(self, logged_in: bool) -> None:
        """Whether the bridge is logged in to the Child's Spotify Account."""
        self._spotify_logged_in = logged_in
        self._send_spotify_state()

    def _soloist_reported(self, event: str) -> None:
        logged_in = self._soloist.reported.logged_in
        if logged_in != self._spotify_logged_in:
            self.set_spotify_logged_in(logged_in)
        if self._context:
            self._context.reported(event)
        self._uninvited.check()
        self._keep_full_volume()

    def _keep_full_volume(self) -> None:
        """Only the box sets the volume. With --volume-passthrough Soloist's sound does not depend on it; this shows
        in the Spotify app that it has no effect, and helps should the option not work."""
        volume = self._soloist.reported.volume
        if volume not in (FULL_VOLUME, self._volume):  # the same again: setting it back has not worked
            self._soloist.send("set_volume", volume=FULL_VOLUME)
        self._volume = volume

    def _wants_soloist(self) -> bool:
        return self._context is not None and self._context.playback.wants_soloist

    def set_soloist_days_left(self, days: int | None) -> None:
        """Until the installed build of Soloist expires: 0 once it has, None if unknown."""
        if days != self._soloist_days_left:
            self._soloist_days_left = days
            self._send_spotify_state()

    async def _serve(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        peer = writer.get_extra_info("peername")  # None if it is gone already
        address = peer[0] if peer else "unknown"
        try:
            if not is_home_address(address):
                raise link.LinkError("not from the home network")
            self._waiting.append(writer)
            if len(self._waiting) > self._limits.waiting:
                self._waiting.pop(0).transport.abort()
            async with asyncio.timeout(self._limits.handshake_s):
                await self._authenticate(address, reader, writer)
            await self._talk(address, reader, writer)
        except Refusal as refusal:
            log.warning("refused %s: %s", address, refusal)
            writer.write(refusal.answer)
        except TimeoutError:
            log.warning("%s fell silent", address)
        except (OSError, EOFError, link.LinkError) as error:
            log.info("connection to %s ended: %s", address, error)
        finally:
            if writer in self._waiting:
                self._waiting.remove(writer)
            if self._box is writer:
                self._box = None
                self._stop_stream()
            writer.close()

    async def _authenticate(self, address: str, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        hello = await self._expect(link.HELLO, reader)
        version = link.version_of(hello)
        if version != link.VERSION:
            raise Refusal(link.UNKNOWN_VERSION, f"it speaks version {version} of the link, not {link.VERSION}")
        box_nonce = link.nonce_of(hello)
        self._check_wait(address)
        bridge_nonce = os.urandom(link.NONCE_BYTES)
        writer.write(link.challenge(bridge_nonce))
        proof = await self._expect(link.PROOF, reader)
        # Again: another connection may have guessed wrong in the meantime.
        self._check_wait(address)
        if not hmac.compare_digest(proof, link.box_proof(self._code, box_nonce, bridge_nonce)):
            self._attempts.wrong(address, self._clock())
            raise Refusal(link.WRONG_CODE, "wrong code")
        self._attempts.right(address)
        writer.write(link.frame(link.WELCOME, link.bridge_proof(self._code, box_nonce, bridge_nonce)))

    def _check_wait(self, address: str) -> None:
        wait_s = self._attempts.wait_s(address, self._clock())
        if wait_s > 0:
            raise Refusal(link.TOO_MANY_ATTEMPTS, "too many wrong codes", math.ceil(wait_s))

    @staticmethod
    async def _expect(type: int, reader: asyncio.StreamReader) -> bytes:
        frame = await link.read_frame(reader, link.MAX_HANDSHAKE_PAYLOAD)
        if frame.type != type:
            raise link.LinkError(f"frame type {frame.type} instead of {type}")
        return frame.payload

    async def _talk(self, address: str, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        if writer not in self._waiting:
            raise link.LinkError("displaced by newer connections")
        self._waiting.remove(writer)
        if self._box:
            self._box.transport.abort()
            self._stop_stream()
        self._box = writer
        writer.get_extra_info("socket").setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, SEND_BUFFER_BYTES)
        writer.transport.set_write_buffer_limits(high=0)  # drain() waits until the kernel has taken everything
        log.info("box connected from %s", address)
        self._send_spotify_state()
        heartbeats = asyncio.create_task(self._send_heartbeats(writer))
        try:
            while True:
                async with asyncio.timeout(self._limits.silence_s):
                    frame = await link.read_frame(reader, link.MAX_PAYLOAD)
                if self._box is not writer:
                    raise link.LinkError("replaced by a newer connection")
                if frame.type == link.CONTROL:
                    self._handle(link.control_message(frame.payload), frame.stream, writer)
                elif frame.type == link.CREDIT:
                    credit = link.credit_bytes(frame.payload)
                    if self._stream and self._stream.number == frame.stream:
                        self._stream.add_credit(credit)
        finally:
            heartbeats.cancel()

    def _handle(self, message: dict, number: int, writer: asyncio.StreamWriter) -> None:
        match message.get("type"):
            case "tone":
                self._make_way(number)
                self._start_stream(number, self._tone(), writer)
            case "play":
                self._play_context(message, number, writer)
            case "skip":
                self._skip(message, number, writer)
            case "pause" if self._context and self._stream.number == number:
                self._context.pause()
            case "resume" if self._context and self._stream.number == number:
                self._context.resume()
            case "stop":
                if self._stream and self._stream.number == number:
                    if self._context:
                        self._context.close()
                        self._uninvited.check()
                    self._stream.stop()
            case "stats":
                self._reports.log(message)

    def _play_context(self, message: dict, number: int, writer: asyncio.StreamWriter) -> None:
        start = _start_of(message)
        if not self._soloist or not self._pipe:
            log.error("the box wants a Spotify Context, but the service runs without Soloist")
            return
        self._make_way(number)

        def lost(taken_over: bool) -> None:
            # In the stream of the last skip, if there was one.
            message = {"type": "lost"} | ({"reason": "takeover"} if taken_over else {})
            self._send_control(message, self._stream.number)

        self._context = ContextSound(start, self._soloist, self._pipe, lost, self._clock)
        self._start_stream(number, self._context.sound(), writer)

    def _skip(self, message: dict, number: int, writer: asyncio.StreamWriter) -> None:
        step, heard = _skip_of(message)
        context = self._context
        if not context:
            self._make_way(number)
            self._send_control({"type": "lost"}, number)
            return
        self._check_new(number)
        self._stream.stop()
        context.skip(step, heard)  # it goes on in the new stream
        self._start_stream(number, context.sound(), writer)

    def _make_way(self, number: int) -> None:
        """Ends the stream so far, for a new one with this number."""
        self._check_new(number)
        self._stop_stream()

    def _check_new(self, number: int) -> None:
        if number <= (self._stream.number if self._stream else 0):
            raise link.LinkError(f"stream number {number} is not a new one")

    def _start_stream(self, number: int, source: SoundSource, writer: asyncio.StreamWriter) -> None:
        self._stream = Stream(number, source, writer, self._pace.restarted(), self.playing.sound_sent)

    def _stop_stream(self) -> None:
        if self._stream:
            self._stream.stop()
        if self._context:
            self._context.close()
        self._stream = None
        self._context = None
        if self._uninvited:
            self._uninvited.check()

    async def _send_heartbeats(self, writer: asyncio.StreamWriter) -> None:
        while True:
            await asyncio.sleep(self._limits.heartbeat_s)
            writer.write(link.frame(link.HEARTBEAT))

    def _send_spotify_state(self) -> None:
        message = {"type": "spotify", "loggedIn": self._spotify_logged_in}
        if self._soloist_days_left is not None:
            message["soloistDaysLeft"] = self._soloist_days_left
        self._send_control(message)

    def _send_control(self, message: dict, stream: int = 0) -> None:
        if self._box:
            self._box.write(link.control(message, stream))
