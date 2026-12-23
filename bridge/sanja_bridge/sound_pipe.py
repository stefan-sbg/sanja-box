"""The pipe that PulseAudio puts Soloist's sound into (system/bridge.pa).

Whoever reads it sets the pace: PulseAudio renders as fast as it is read, and
fills up with silence what Soloist does not deliver in time.
"""

import asyncio
import errno
import fcntl
import logging
import os
import select
import stat
from pathlib import Path

from .sound import CHUNK_BYTES, FRAME_BYTES

log = logging.getLogger(__name__)

# 23 ms. The kernel's default (372 ms) would be filled at once, faster than
# Soloist delivers, which causes a gap after every start.
PIPE_BYTES = 4096
CHECK_S = 0.25


class SoundPipe:
    def __init__(self, path: Path):
        self._path = path
        self._fd: int | None = None
        self._opened = asyncio.Event()
        self._rest = b""  # of a sample frame

    async def keep_open(self) -> None:
        """Opens the pipe, and the new one after PulseAudio was restarted, until cancelled."""
        missing = False
        try:
            while True:
                if self._fd is not None and self._is_gone():
                    self._close()
                if self._fd is None:
                    try:
                        self._open()
                        log.info("the sound output is there")
                        missing = False
                    except OSError as error:
                        if not missing:  # once, not four times a second
                            log.warning("no sound output: %s", error)
                        missing = True
                await asyncio.sleep(CHECK_S)
        finally:
            self._close()

    async def wait_open(self) -> None:
        await self._opened.wait()

    async def read(self) -> bytes:
        """The next sound, whole sample frames and at most CHUNK_BYTES. Waits until there is some."""
        while True:
            await self._opened.wait()
            try:
                data = os.read(self._fd, CHUNK_BYTES - len(self._rest))
            except BlockingIOError:
                await self._readable()
                continue
            if not data:  # nobody writes: PulseAudio is gone
                self._close()
                continue
            data = self._rest + data
            whole = len(data) - len(data) % FRAME_BYTES
            self._rest = data[whole:]
            if whole:
                return data[:whole]

    def is_empty(self) -> bool:
        """Nothing is there to read at the moment."""
        if self._fd is None:
            return True
        poll = select.poll()
        poll.register(self._fd, select.POLLIN)
        return not poll.poll(0)

    async def _readable(self) -> None:
        loop = asyncio.get_running_loop()
        fd, readable = self._fd, asyncio.Event()
        loop.add_reader(fd, readable.set)
        try:
            # keep_open() may close the pipe meanwhile, which epoll keeps quiet about.
            await asyncio.wait_for(readable.wait(), CHECK_S)
        except TimeoutError:
            pass
        finally:
            if self._fd == fd:
                loop.remove_reader(fd)

    def _open(self) -> None:
        fd = os.open(self._path, os.O_RDONLY | os.O_NONBLOCK | os.O_CLOEXEC)
        try:
            if not stat.S_ISFIFO(os.fstat(fd).st_mode):
                raise OSError(f"{self._path} is not a pipe")
            try:
                fcntl.fcntl(fd, fcntl.F_SETPIPE_SZ, PIPE_BYTES)
            except OSError as error:
                if error.errno != errno.EBUSY:
                    raise
                os.read(fd, 1 << 20)  # it holds more than that: old sound
                fcntl.fcntl(fd, fcntl.F_SETPIPE_SZ, PIPE_BYTES)
        except BaseException:
            os.close(fd)
            raise
        self._fd = fd
        self._rest = b""
        self._opened.set()

    def _is_gone(self) -> bool:
        try:
            if os.stat(self._path).st_ino != os.fstat(self._fd).st_ino:
                return True
        except OSError:
            return True
        poll = select.poll()
        poll.register(self._fd, 0)
        return bool(poll.poll(0))  # only a hang-up shows

    def _close(self) -> None:
        if self._fd is None:
            return
        asyncio.get_running_loop().remove_reader(self._fd)
        os.close(self._fd)
        self._fd = None
        self._opened.clear()
