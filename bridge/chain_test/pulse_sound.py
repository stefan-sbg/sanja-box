"""Numbered sound to a real PulseAudio, from a client that pauses its stream as Soloist does (libpulse)."""

import ctypes
import os
import time
from ctypes import POINTER, c_char_p, c_int, c_int64, c_size_t, c_uint8, c_uint32, c_void_p

from tests.numbered_sound import FRAME, Numbers

RATE = 44100
AHEAD_BYTES = RATE // 4 * FRAME
UNSET = 0xFFFFFFFF
S16LE, READY, START_CORKED = 3, 4, 1
STREAM_READY = 2


class SampleSpec(ctypes.Structure):
    _fields_ = [("format", c_int), ("rate", c_uint32), ("channels", c_uint8)]


class BufferAttr(ctypes.Structure):
    _fields_ = [(name, c_uint32) for name in ("maxlength", "tlength", "prebuf", "minreq", "fragsize")]


def _library() -> ctypes.CDLL:
    pulse = ctypes.CDLL("libpulse.so.0")
    for name, result, *arguments in (
        ("threaded_mainloop_new", c_void_p),
        ("threaded_mainloop_start", c_int, c_void_p),
        ("threaded_mainloop_stop", None, c_void_p),
        ("threaded_mainloop_free", None, c_void_p),
        ("threaded_mainloop_lock", None, c_void_p),
        ("threaded_mainloop_unlock", None, c_void_p),
        ("threaded_mainloop_get_api", c_void_p, c_void_p),
        ("context_new", c_void_p, c_void_p, c_char_p),
        ("context_connect", c_int, c_void_p, c_char_p, c_int, c_void_p),
        ("context_get_state", c_int, c_void_p),
        ("context_disconnect", None, c_void_p),
        ("stream_new", c_void_p, c_void_p, c_char_p, POINTER(SampleSpec), c_void_p),
        ("stream_connect_playback", c_int, c_void_p, c_char_p, POINTER(BufferAttr), c_int, c_void_p, c_void_p),
        ("stream_get_state", c_int, c_void_p),
        ("stream_writable_size", c_size_t, c_void_p),
        ("stream_write", c_int, c_void_p, c_char_p, c_size_t, c_void_p, c_int64, c_int),
        ("stream_cork", c_void_p, c_void_p, c_int, c_void_p, c_void_p),
        ("stream_flush", c_void_p, c_void_p, c_void_p, c_void_p),
    ):
        function = getattr(pulse, f"pa_{name}")
        function.restype, function.argtypes = result, arguments
    return pulse


class PulseSound:
    """A sink for the simulated Soloist."""

    def __init__(self):
        self.numbers = Numbers()
        self._pulse = _library()
        self._corked = True
        self._loop = self._pulse.pa_threaded_mainloop_new()
        self._context = self._pulse.pa_context_new(self._pulse.pa_threaded_mainloop_get_api(self._loop), b"Spotify")
        self._pulse.pa_context_connect(self._context, None, 0, None)
        self._pulse.pa_threaded_mainloop_start(self._loop)
        self._wait(lambda: self._pulse.pa_context_get_state(self._context) == READY)
        spec = SampleSpec(S16LE, RATE, 2)
        attr = BufferAttr(UNSET, AHEAD_BYTES, UNSET, UNSET, UNSET)  # starts once it is full
        with self:
            self._stream = self._pulse.pa_stream_new(self._context, b"Spotify", ctypes.byref(spec), None)
            self._pulse.pa_stream_connect_playback(
                self._stream, os.environb[b"PULSE_SINK"], ctypes.byref(attr), START_CORKED, None, None
            )
        self._wait(lambda: self._pulse.pa_stream_get_state(self._stream) == STREAM_READY)

    def __enter__(self):
        self._pulse.pa_threaded_mainloop_lock(self._loop)

    def __exit__(self, *_):
        self._pulse.pa_threaded_mainloop_unlock(self._loop)

    def _wait(self, condition) -> None:
        deadline = time.monotonic() + 5
        while True:
            with self:
                if condition():
                    return
            if time.monotonic() > deadline:
                raise OSError("PulseAudio does not answer")
            time.sleep(0.002)

    def _cork(self, corked: bool) -> None:
        self._corked = corked
        with self:
            self._pulse.pa_stream_cork(self._stream, corked, None, None)

    def write(self, frames: int, silent: bool = False) -> None:
        data = self.numbers.next(frames, silent)
        if self._corked:
            self._cork(False)
        with self:
            self._pulse.pa_stream_write(self._stream, data, len(data), None, 0, 0)
        while not self._corked:
            with self:
                if self._pulse.pa_stream_writable_size(self._stream) >= len(data):
                    return
            time.sleep(0.002)

    def pause(self) -> None:
        self._cork(True)

    def flush(self) -> None:
        with self:
            self._pulse.pa_stream_flush(self._stream, None, None)

    def close(self) -> None:
        """Its last sound plays out; the stream stays, without anything to play."""

    def stop(self) -> None:
        self._pulse.pa_threaded_mainloop_stop(self._loop)
        self._pulse.pa_context_disconnect(self._context)
        self._pulse.pa_threaded_mainloop_free(self._loop)
