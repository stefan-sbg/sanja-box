"""Sends one stream of sound to the box, only as much as it has room for."""

import asyncio
import contextlib
import logging
from collections.abc import AsyncGenerator, Callable
from dataclasses import dataclass

from . import link
from .pace import Pace

log = logging.getLogger(__name__)

FRAME_BYTES = 4  # one sample frame: 16-bit little-endian, left and right, 44.1 kHz
CHUNK_BYTES = link.MAX_PAYLOAD


@dataclass(frozen=True)
class Track:
    """The sound after this belongs to this Track, from this offset on."""

    index: int  # within the Content, 0 = first
    offset_ms: int = 0
    duration_ms: int = 0  # 0 while unknown


# Yields sound (whole sample frames, at most CHUNK_BYTES) and Track changes in
# the order they are to be heard; its end is the end of the Content. It is
# asked for more only when the box has room and the pace allows it, and is
# closed when the stream is over.
SoundSource = AsyncGenerator[bytes | Track, None]


class Stream:
    """One stream to the box, from its start until it ends or is stopped."""

    def __init__(self, number: int, source: SoundSource, writer: asyncio.StreamWriter, pace: Pace,
                 sound_sent: Callable[[], None]):  # fmt: skip
        self.number = number
        self._source = source
        self._writer = writer
        self._pace = pace
        self._sound_sent = sound_sent
        self._credit = 0
        self._more_credit = asyncio.Event()
        self._task = asyncio.create_task(self._run())

    def add_credit(self, bytes: int) -> None:
        self._credit += bytes
        self._more_credit.set()

    def stop(self) -> None:
        """Nothing of the stream is sent after this."""
        self._task.cancel()

    async def _run(self) -> None:
        try:
            async with contextlib.aclosing(self._source) as source:
                while True:
                    await self._room_for_a_chunk()
                    await asyncio.sleep(self._pace.delay())
                    item = await anext(source, None)
                    if item is None:
                        break
                    if isinstance(item, Track):
                        self._writer.write(link.track_marker(self.number, item.index, item.offset_ms, item.duration_ms))
                        continue
                    self._writer.write(link.frame(link.SOUND, item, self.number))
                    self._sound_sent()
                    self._credit -= len(item)
                    self._pace.passed(len(item) // FRAME_BYTES)
                    await self._writer.drain()
            self._writer.write(link.end_marker(self.number))
        except OSError:
            pass  # the connection is over, which its reader notices too
        except Exception:
            log.exception("stream %d broke off", self.number)

    async def _room_for_a_chunk(self) -> None:
        while self._credit < CHUNK_BYTES:
            self._more_credit.clear()
            await self._more_credit.wait()
