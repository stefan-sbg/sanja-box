"""What counts as a gap and what as a stall, from sound and events alone."""

import os
import struct
import tempfile
import threading
import time
import unittest
from pathlib import Path

from soloist_test.judging import judge
from soloist_test.meter import NoData, Silence, SoundMeter

RATE = 44100


def sound(seconds: float, sample: int = 8000) -> bytes:
    return struct.pack("<hh", sample, sample) * int(seconds * RATE)


class Metering(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.pipe = Path(directory.name) / "sound"
        os.mkfifo(self.pipe)
        self.meter = SoundMeter(self.pipe, pace=20, fast_pace=40)
        self.meter.start()
        self.addCleanup(self.meter.stop)
        self.writer = os.open(self.pipe, os.O_WRONLY)
        self.addCleanup(os.close, self.writer)

    def write(self, data: bytes) -> None:
        while data:
            data = data[os.write(self.writer, data) :]

    def settle(self, frames: int) -> None:
        deadline = time.monotonic() + 5
        while self.meter.frames < frames and time.monotonic() < deadline:
            time.sleep(0.01)
        self.assertEqual(self.meter.frames, frames)

    def test_silence_that_cuts_the_sound_off_is_found_with_its_length(self):
        self.write(sound(1) + bytes(int(0.3 * RATE) * 4) + sound(1))
        self.settle(2 * RATE + int(0.3 * RATE))
        [silence] = self.meter.silences
        self.assertAlmostEqual(silence.seconds, 0.3, places=3)
        self.assertAlmostEqual(silence.at_sound_s, 1.0, places=3)
        self.assertTrue(silence.abrupt)

    def test_a_quiet_ending_is_not_abrupt(self):
        fading = b"".join(sound(0.01, level) for level in (4000, 1000, 200, 20, 2))
        self.write(sound(1) + fading + bytes(int(0.3 * RATE) * 4) + sound(1))
        self.settle(2 * RATE + int(0.3 * RATE) + int(0.01 * RATE) * 5)
        self.assertFalse(self.meter.silences[0].abrupt)

    def test_a_few_zero_samples_are_music(self):
        self.write(sound(1) + bytes(int(0.02 * RATE) * 4) + sound(1))
        self.settle(2 * RATE + int(0.02 * RATE))
        self.assertEqual(self.meter.silences, [])

    def test_the_reader_keeps_the_pace(self):
        slow = SoundMeter(self.pipe, pace=2, fast_pace=2)
        self.meter.stop()
        slow.start()
        self.addCleanup(slow.stop)
        began = time.monotonic()
        threading.Thread(target=self.write, args=(sound(2),), daemon=True).start()
        while slow.frames < 2 * RATE and time.monotonic() - began < 5:
            time.sleep(0.01)
        self.assertAlmostEqual(time.monotonic() - began, 1.0, delta=0.15)

    def test_missing_data_is_measured(self):
        self.write(sound(1))
        time.sleep(0.6)
        self.write(sound(1))
        self.settle(2 * RATE)
        [missing] = self.meter.missing
        self.assertAlmostEqual(missing.seconds, 0.6, delta=0.15)


class Judging(unittest.TestCase):
    PLAYING = [(0.0, "track", ""), (0.2, "status", "playing")]

    def silence(self, at: float, seconds: float, abrupt=True) -> Silence:
        return Silence(began=at, seconds=seconds, at_sound_s=at, abrupt=abrupt)

    def test_sound_without_silence_is_clean(self):
        verdict = judge(self.PLAYING, [], [], until=100)
        self.assertEqual((verdict.gaps, verdict.stalls, verdict.unclear), ([], [], []))

    def test_silence_in_the_middle_of_a_track_is_a_gap(self):
        self.assertEqual(len(judge(self.PLAYING, [self.silence(50, 0.3)], [], until=100).gaps), 1)

    def test_a_soft_pause_in_a_track_may_belong_to_it(self):
        verdict = judge(self.PLAYING, [self.silence(50, 0.8, abrupt=False)], [], until=100)
        self.assertEqual((len(verdict.gaps), len(verdict.unclear)), (0, 1))

    def test_silence_around_a_track_change_belongs_to_the_change(self):
        events = [*self.PLAYING, (60.0, "track", "")]
        verdict = judge(events, [self.silence(59.5, 1.2)], [], until=100)
        self.assertEqual((verdict.gaps, verdict.stalls), ([], []))
        self.assertEqual(verdict.changes, [1.2])

    def test_a_next_track_that_stays_silent_is_a_stall(self):
        events = [*self.PLAYING, (60.0, "track", "")]
        self.assertEqual(len(judge(events, [self.silence(59.5, 7)], [], until=100).stalls), 1)

    def test_five_seconds_without_sound_are_a_stall_whatever_they_are(self):
        self.assertEqual(len(judge(self.PLAYING, [self.silence(50, 6, abrupt=False)], [], until=100).stalls), 1)
        self.assertEqual(len(judge(self.PLAYING, [], [NoData(began=50, seconds=6)], until=100).stalls), 1)

    def test_short_missing_data_while_playing_is_a_gap(self):
        self.assertEqual(len(judge(self.PLAYING, [], [NoData(began=50, seconds=1)], until=100).gaps), 1)

    def test_a_pause_nobody_asked_for_is_a_stall(self):
        events = [*self.PLAYING, (50.0, "status", "buffering"), (58.0, "status", "playing")]
        verdict = judge(events, [], [NoData(began=50.1, seconds=7.9)], until=100)
        self.assertEqual([round(stall.seconds) for stall in verdict.stalls], [8])
        self.assertEqual(verdict.gaps, [])

    def test_what_the_script_does_itself_does_not_count(self):
        events = [*self.PLAYING, (50.0, "restart", ""), (50.1, "status", "buffering"), (54.0, "status", "playing")]
        verdict = judge(events, [], [NoData(began=50, seconds=4)], until=100)
        self.assertEqual((verdict.gaps, verdict.stalls), ([], []))

    def test_a_stall_the_script_ends_with_a_restart_still_counts(self):
        events = [*self.PLAYING, (60.0, "restart", ""), (60.2, "status", "buffering"), (61.0, "status", "playing")]
        verdict = judge(events, [], [NoData(began=50, seconds=11)], until=100)
        self.assertEqual([round(stall.seconds) for stall in verdict.stalls], [10])


if __name__ == "__main__":
    unittest.main()
