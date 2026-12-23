"""How much of a Track has been captured: its places in the sound, by counting bytes."""

from .pace import SAMPLE_RATE
from .sound import FRAME_BYTES, Track


class CapturedTrack:
    """A Track from its last marker on."""

    def __init__(self, marker: Track):
        self._offset_ms = marker.offset_ms
        self.duration_ms = marker.duration_ms  # 0 while unknown
        self._captured = 0  # bytes since then
        self._sounded = 0  # of these, up to the last one that is not silent
        self._left_out = 0  # bytes of silence that may belong to it

    def add(self, sound: bytes) -> None:
        if sounding := len(sound.rstrip(b"\0")):
            self._sounded = self._captured + sounding + -sounding % FRAME_BYTES
        self._captured += len(sound)

    def leave_out(self, silence: bytes) -> None:
        self._left_out += len(silence)

    @property
    def has_sound(self) -> bool:
        return self._captured > 0

    @property
    def place_ms(self) -> int:
        return self._offset_ms + ms_of(self._captured)

    @property
    def last_heard_ms(self) -> int:
        """Where the silence began, if there is some now."""
        return self._offset_ms + ms_of(self._sounded)

    @property
    def left_ms(self) -> int:
        """By its duration; not positive if that is unknown."""
        return self.duration_ms - self.place_ms

    @property
    def left_at_least_ms(self) -> int:
        """If the silence that was left out belonged to the Track. For the end: rather lose a bit of the last
        Track than hear Autoplay."""
        return self.left_ms - ms_of(self._left_out)


def ms_of(size: int) -> int:
    return size // FRAME_BYTES * 1000 // SAMPLE_RATE


def bytes_of(ms: int) -> int:
    return ms * SAMPLE_RATE // 1000 * FRAME_BYTES
