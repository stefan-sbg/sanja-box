"""Where the simulated Soloist's sound goes. Whoever takes it sets the pace.

A sink has write(frames, silent), flush() and close(); all three may block and
are called from one worker thread. It may have pause(), which is called from
elsewhere: it keeps what is not played yet until the next write() and lets a
write() that waits return.
"""

import array
import ctypes
import math
import time

RATE = 44100


class SilentClock:
    """No sound at all, only the time it would take; needs no PulseAudio."""

    def __init__(self, speed: float = 1.0):
        self._speed = speed

    def write(self, frames: int, silent: bool = False) -> None:
        time.sleep(frames / RATE / self._speed)

    def flush(self) -> None: ...
    def close(self) -> None: ...


class _SampleSpec(ctypes.Structure):
    _fields_ = [("format", ctypes.c_int), ("rate", ctypes.c_uint32), ("channels", ctypes.c_uint8)]


class _BufferAttr(ctypes.Structure):
    _fields_ = [(name, ctypes.c_uint32) for name in ("maxlength", "tlength", "prebuf", "minreq", "fragsize")]


class PulseSound:
    """A tone to PulseAudio as 32-bit float, the format of the real Soloist.

    The stream exists only while there is something to play, so a pause leaves
    the sink without data, as the real one's corked stream should.
    """

    _FLOAT32LE = 5
    _PLAYBACK = 1
    _UNSET = 0xFFFFFFFF
    _AHEAD_S = 0.25

    def __init__(self):
        self._pulse = ctypes.CDLL("libpulse-simple.so.0")
        self._pulse.pa_simple_new.restype = ctypes.c_void_p
        for name in ("write", "flush", "free"):
            getattr(self._pulse, f"pa_simple_{name}").argtypes = {
                "write": [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p],
                "flush": [ctypes.c_void_p, ctypes.c_void_p],
                "free": [ctypes.c_void_p],
            }[name]
        self._stream = None
        # One second of a 441 Hz tone, shifted so that no sample is ever zero:
        # every zero the reader sees was inserted on the way.
        tone = array.array("f")
        for frame in range(RATE):
            sample = 0.25 * math.sin(2 * math.pi * 441 * (frame + 0.37) / RATE) + 0.0011
            tone.extend((sample, sample))
        self._tone = tone.tobytes()
        self._at = 0

    def _open(self):
        spec = _SampleSpec(self._FLOAT32LE, RATE, 2)
        ahead = int(self._AHEAD_S * RATE) * 8
        attr = _BufferAttr(self._UNSET, ahead, self._UNSET, self._UNSET, self._UNSET)
        error = ctypes.c_int()
        stream = self._pulse.pa_simple_new(
            None, b"Spotify", self._PLAYBACK, None, b"Spotify",
            ctypes.byref(spec), None, ctypes.byref(attr), ctypes.byref(error),
        )  # fmt: skip
        if not stream:
            raise OSError(f"no PulseAudio (error {error.value})")
        self._stream = stream

    def write(self, frames: int, silent: bool = False) -> None:
        if self._stream is None:
            self._open()
        if silent:
            data = bytes(frames * 8)
        else:
            start = self._at * 8
            data = (self._tone + self._tone)[start : start + frames * 8]
            self._at = (self._at + frames) % RATE
        self._pulse.pa_simple_write(self._stream, data, len(data), None)

    def flush(self) -> None:
        if self._stream is not None:
            self._pulse.pa_simple_flush(self._stream, None)
            self._pulse.pa_simple_free(self._stream)
            self._stream = None

    close = flush
