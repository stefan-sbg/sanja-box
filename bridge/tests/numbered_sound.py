"""Sound for the simulated Soloist that ends up in a pipe, as PulseAudio's pipe sink makes one.

Every sample frame says which Track it is from and carries a number, so that
lost, repeated, stale and foreign sound shows.
"""

import fcntl
import os
import select
import struct
import threading
from collections import deque
from pathlib import Path

FRAME = 4
PIPE_BYTES = 4096


class Numbers:
    """Makes the sound."""

    def __init__(self):
        self.track_uri = lambda: ""  # which Track is being played
        self.uris: list[str] = [""]  # a Track's code in the sound is its place here
        self._numbers: dict[int, int] = {}

    def next(self, frames: int, silent: bool = False) -> bytes:
        uri = self.track_uri()
        if uri not in self.uris:
            self.uris.append(uri)
        code = self.uris.index(uri)
        first = self._numbers.get(code, 0)
        self._numbers[code] = first + frames
        if silent:
            return bytes(frames * FRAME)
        return b"".join(struct.pack("<HH", (first + n) & 0xFFFF, code) for n in range(frames))

    def tracks_in(self, sound: bytes) -> list[tuple[str, int, int]]:
        """Runs of consecutive sample frames: the Track's URI (empty: silence), the first number and the length."""
        runs: list[list[int]] = []
        for number, code in struct.iter_unpack("<HH", sound):
            follows = runs and runs[-1][0] == code and number == (code and (runs[-1][1] + runs[-1][2]) & 0xFFFF)
            if follows:
                runs[-1][2] += 1
            else:
                runs.append([code, number, 1])
        return [(self.uris[code] if code < len(self.uris) else "?", first, length) for code, first, length in runs]


class NumberedPipe:
    """Takes 250 ms ahead of the reader, like a PulseAudio stream."""

    AHEAD = 11025  # sample frames

    def __init__(self, path: Path):
        self.path = path
        self.numbers = Numbers()
        self.insert_silence = threading.Event()  # what PulseAudio does while its client has nothing
        self._waiting: deque[bytes] = deque()
        self._corked = False
        self._changed = threading.Condition()
        self._closed = False
        self._make()
        self._thread = threading.Thread(target=self._render, daemon=True)
        self._thread.start()

    def _make(self) -> None:
        os.mkfifo(self.path)
        self._fd = os.open(self.path, os.O_RDWR | os.O_NONBLOCK)
        fcntl.fcntl(self._fd, fcntl.F_SETPIPE_SZ, 65536)  # the kernel's default: the reader has to shrink it

    def restart(self) -> None:
        """PulseAudio was restarted: another pipe at the same place."""
        with self._changed:
            os.close(self._fd)
            self.path.unlink()
            self._waiting.clear()
            self._make()

    @property
    def pipe_bytes(self) -> int:
        return fcntl.fcntl(self._fd, fcntl.F_GETPIPE_SZ)

    # --- the sink ---

    def write(self, frames: int, silent: bool = False) -> None:
        data = self.numbers.next(frames, silent)
        with self._changed:
            self._corked = False
            self._waiting.append(data)
            self._changed.notify_all()
            self._changed.wait_for(lambda: self._corked or self._closed or self._ahead() < self.AHEAD)

    def pause(self) -> None:
        with self._changed:
            self._corked = True
            self._changed.notify_all()

    def flush(self) -> None:
        with self._changed:
            self._waiting.clear()

    def close(self) -> None:
        """The client is gone; what it has written plays out."""

    # --- PulseAudio ---

    def stop(self) -> None:
        with self._changed:
            self._closed = True
            self._changed.notify_all()
        self._thread.join()
        os.close(self._fd)

    def _ahead(self) -> int:
        return sum(map(len, self._waiting)) // FRAME

    def _render(self) -> None:
        while not self._closed:
            with self._changed:
                self._changed.wait_for(
                    lambda: self._closed or self.insert_silence.is_set() or (self._waiting and not self._corked), 0.05
                )
                sound = bool(self._waiting) and not self._corked
                if self._closed or not (sound or self.insert_silence.is_set()):
                    continue
                if not select.select([], [self._fd], [], 0)[1]:
                    self._changed.wait(0.002)
                    continue
                if not sound:
                    os.write(self._fd, bytes(PIPE_BYTES))
                    continue
                data = self._waiting.popleft()
                try:
                    written = os.write(self._fd, data[:PIPE_BYTES])
                except BlockingIOError:
                    written = 0
                if data[written:]:
                    self._waiting.appendleft(data[written:])
                self._changed.notify_all()

