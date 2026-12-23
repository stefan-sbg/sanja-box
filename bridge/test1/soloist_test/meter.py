"""Takes Soloist's sound from the pipe and measures it. Keeps no sound.

The reader sets the pace: PulseAudio's pipe sink renders as fast as it is
read, and fills up with silence if it is read faster than Soloist delivers.
"""

import array
import fcntl
import os
import select
import threading
import time
from dataclasses import dataclass
from pathlib import Path

RATE = 44100
FRAME = 4
PIPE_BYTES = 4096  # 23 ms; the default 64 KiB causes gaps after every start
FAST_START_S = 0.5
SILENCE_S = 0.05
MISSING_S = 0.25
EDGE_FRAMES = RATE // 100  # the last 10 ms before a silence
ABRUPT_LEVEL = 330  # 1 % of full scale


@dataclass(frozen=True)
class Silence:
    """A run of zero samples between sound."""

    began: float  # time.monotonic()
    seconds: float  # of sound
    at_sound_s: float
    abrupt: bool  # cut the sound off, instead of following a quiet ending


@dataclass(frozen=True)
class NoData:
    """A time in which the pipe delivered nothing."""

    began: float
    seconds: float


def _peak(data: bytes) -> int:
    samples = array.array("h", data)
    return max(max(samples), -min(samples)) if samples else 0


class SoundMeter:
    def __init__(self, pipe: Path, pace: float = 1.1, fast_pace: float = 4.0):
        self.frames = 0
        self.silences: list[Silence] = []
        self.missing: list[NoData] = []
        self.last_sound = 0.0  # when the last sample other than zero came
        self._pace = pace
        self._fast_pace = fast_pace
        self._fast_frames = int(FAST_START_S * RATE)
        self._zeros = 0
        self._zeros_began = 0.0
        self._edge = b""
        self._last_data = 0.0
        self._stopping = threading.Event()
        self._fd = os.open(pipe, os.O_RDONLY | os.O_NONBLOCK)
        fcntl.fcntl(self._fd, fcntl.F_SETPIPE_SZ, PIPE_BYTES)
        self._thread = threading.Thread(target=self._run, daemon=True)

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        if self._stopping.is_set():
            return
        self._stopping.set()
        self._thread.join()
        os.close(self._fd)
        now = time.monotonic()
        self._end_silence(self.frames)
        if self._last_data and now - self._last_data >= MISSING_S:
            self.missing.append(NoData(self._last_data, now - self._last_data))

    def fresh_start(self) -> None:
        """The box threw its buffer away: collect the first 0.5 s fast."""
        self._fast_frames = int(FAST_START_S * RATE)

    def wait_for_sound(self, since: float, timeout: float) -> float | None:
        """Seconds from `since` to the first sound after it, None if none came."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.last_sound > since:
                return self.last_sound - since
            time.sleep(0.02)
        return None

    def _run(self) -> None:
        readable = select.poll()
        readable.register(self._fd, select.POLLIN)
        due = time.monotonic()
        rest = b""
        while not self._stopping.is_set():
            now = time.monotonic()
            if due > now:
                time.sleep(due - now)
            # Lost time is not made up with a burst: that would cause gaps.
            due = max(due, now - 0.05)
            events = readable.poll(100)
            if not events or not events[0][1] & select.POLLIN:
                if events:  # no writer at the other end
                    time.sleep(0.02)
                continue
            try:
                data = rest + os.read(self._fd, PIPE_BYTES)
            except BlockingIOError:
                continue
            whole = len(data) - len(data) % FRAME
            data, rest = data[:whole], data[whole:]
            count = whole // FRAME
            self._measure(data, count)
            fast = self._fast_frames > 0
            self._fast_frames = max(0, self._fast_frames - count)
            due += count / RATE / (self._fast_pace if fast else self._pace)

    def _measure(self, data: bytes, count: int) -> None:
        now = time.monotonic()
        if self._last_data and now - self._last_data >= MISSING_S:
            self.missing.append(NoData(self._last_data, now - self._last_data))
        self._last_data = now
        leading = (len(data) - len(data.lstrip(b"\0"))) // FRAME
        if self._zeros == 0 and leading:
            self._zeros_began = now
        self._zeros += leading
        if leading < count:
            trailing = (len(data) - len(data.rstrip(b"\0"))) // FRAME
            self._end_silence(self.frames + leading)
            self.last_sound = now
            sounding = data[: len(data) - trailing * FRAME]
            self._edge = (self._edge + sounding)[-EDGE_FRAMES * FRAME :]
            if trailing:
                self._zeros, self._zeros_began = trailing, now
        self.frames += count

    def _end_silence(self, end_frame: int) -> None:
        seconds = self._zeros / RATE
        if seconds >= SILENCE_S and self._edge:
            abrupt = _peak(self._edge) >= ABRUPT_LEVEL
            self.silences.append(Silence(self._zeros_began, seconds, (end_frame - self._zeros) / RATE, abrupt))
        self._zeros = 0
