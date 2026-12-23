"""Moves the sound of a Spotify Context from the pipe to its stream, as ContextPlayback decides."""

import asyncio
from collections.abc import Callable

from .context_playback import ContextPlayback, Phase, Start
from .pace import SAMPLE_RATE
from .skipping import Place
from .soloist import Soloist
from .sound import FRAME_BYTES, SoundSource
from .sound_pipe import SoundPipe

QUIET_S = 0.3  # without sound, after which nothing more comes of the last Track
LOOK_S = 0.02  # between two looks at an empty pipe while Soloist goes to another Track
SKIM_SPEED = 4  # times the speed of playback, for sound that is thrown away
SKIP_S = 3  # without any sign of a skip getting on, after which something is done about it
MOST_WAITING_BYTES = SAMPLE_RATE * FRAME_BYTES


class ContextSound:
    def __init__(self, start: Start, soloist: Soloist, pipe: SoundPipe, on_lost: Callable[[bool], None],
                 clock: Callable[[], float]):  # fmt: skip
        self.playback = ContextPlayback(start, soloist, on_lost, clock)
        self._pipe = pipe
        self._changed = asyncio.Event()  # there may be something to take or to do
        self._wanted = asyncio.Event()  # as well, for what captures
        self._box_waits = False  # it has room, and there is nothing to take

    def reported(self, event: str) -> None:
        self.playback.reported(event)
        if self._pipe.is_empty():  # before the first sound that belongs to what was reported
            self.playback.pipe_is_empty()
        self._changed.set()
        self._wanted.set()

    def pause(self) -> None:
        self.playback.pause()

    def resume(self) -> None:
        self.playback.resume()

    def skip(self, step: int, heard: Place | None) -> None:
        """The sound goes on in a new sound(); the one so far has to be closed."""
        self.playback.skip(step, heard)

    def close(self) -> None:
        self.playback.close()

    async def sound(self) -> SoundSource:
        capturing = asyncio.create_task(self._capture())
        try:
            while True:
                if (item := self.playback.take()) is not None:
                    yield item
                elif self.playback.phase is Phase.OVER:
                    return
                else:
                    self._changed.clear()
                    self._box_waits = True
                    self._wanted.set()
                    await self._changed.wait()
        finally:
            capturing.cancel()

    async def _capture(self) -> None:
        """Reads the pipe while the box wants more. The stream sets the pace of what it gets."""
        playback = self.playback
        quiet_s = 0.0
        progress, since = None, 0.0  # of a skip
        while playback.phase is not Phase.OVER:
            if not self._box_waits and not (
                playback.must_capture and playback.waiting_bytes < MOST_WAITING_BYTES
            ):
                self._wanted.clear()
                await self._wanted.wait()
                continue
            if self._pipe.is_empty():
                playback.pipe_is_empty()
            sound = b""
            wait_s = LOOK_S if playback.must_capture else QUIET_S
            try:
                async with asyncio.timeout(wait_s):
                    sound = await self._pipe.read()
            except TimeoutError:
                quiet_s += wait_s
                playback.pipe_stayed_empty()
            if playback.phase is not Phase.DRAINING:
                quiet_s = 0
            if sound:
                seconds = len(sound) / FRAME_BYTES / SAMPLE_RATE
                if not playback.captured(sound):
                    quiet_s += seconds
                    await asyncio.sleep(seconds / SKIM_SPEED)
                elif self._box_waits and playback.waiting_bytes:
                    quiet_s = 0
                    self._box_waits = False
                else:
                    quiet_s = 0
                    await asyncio.sleep(seconds)
            now = asyncio.get_running_loop().time()
            if playback.skip_progress != progress:
                progress, since = playback.skip_progress, now
            elif progress and now - since >= SKIP_S:
                playback.skip_is_overdue()
                since = now
            if quiet_s >= QUIET_S:
                playback.nothing_captured()
            self._changed.set()
