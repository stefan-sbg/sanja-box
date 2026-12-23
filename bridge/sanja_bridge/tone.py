"""A test tone in place of Spotify, to test the Wi-Fi and the box on their own."""

import array
import math

from .pace import SAMPLE_RATE
from .sound import CHUNK_BYTES, FRAME_BYTES, SoundSource, Track

# Periods of a whole number of sample frames, and the Tracks a whole number of
# periods, so that the tone has no jump anywhere: every click is a dropout.
PERIODS = (100, 75)  # sample frames: 441 Hz and 588 Hz, in turn, so that Track changes are heard
AMPLITUDE = 8000  # about a quarter of full scale


async def tone(tracks: int = 30, track_s: int = 60) -> SoundSource:
    chunk_frames = CHUNK_BYTES // FRAME_BYTES
    for index in range(tracks):
        yield Track(index, duration_ms=track_s * 1000)
        period = PERIODS[index % len(PERIODS)]
        wave = _wave(period) * (chunk_frames // period + 2)
        frames = track_s * SAMPLE_RATE
        for start in range(0, frames, chunk_frames):
            at = start % period * FRAME_BYTES
            yield wave[at : at + min(chunk_frames, frames - start) * FRAME_BYTES]


def _wave(period: int) -> bytes:
    samples = array.array("h")
    for n in range(period):
        sample = round(AMPLITUDE * math.sin(2 * math.pi * n / period))
        samples.extend((sample, sample))
    return samples.tobytes()
