"""Sound from the bridge service to a simulated box over TCP."""

import asyncio
import itertools
import time
import unittest

from sanja_bridge.pace import Pace
from sanja_bridge.service import Limits, Service
from sanja_bridge.sound import Track
from sanja_bridge.tone import tone

from .simulated_box import HEARTBEAT, SimulatedBox

CODE = "ABCDEFGH2345"
SECOND = 44100 * 4  # bytes
PLENTY = 100 * SECOND
UNPACED = Pace(start_speed=10000, speed=10000)


async def two_tracks():
    """A short source: 3000 sample frames of 1s, then 2000 of 2s."""
    yield Track(index=4, offset_ms=30000, duration_ms=60000)
    for _ in range(3):
        yield b"\1\0\1\0" * 1000
    yield Track(index=5)
    for _ in range(2):
        yield b"\2\0\2\0" * 1000


async def counting():
    """Sound without end in which every sample frame carries its number."""
    for start in itertools.count(step=1024):
        yield b"".join((n % 2**32).to_bytes(4, "little") for n in range(start, start + 1024))


class SoundTest(unittest.IsolatedAsyncioTestCase):
    async def start(self, source=counting, pace=UNPACED, **limits) -> Service:
        self.service = Service(CODE, Limits(**limits), tone=source, pace=pace)
        await self.service.start("127.0.0.1", 0)
        self.addAsyncCleanup(self.service.stop)
        return self.service

    async def box(self) -> SimulatedBox:
        box = await SimulatedBox(self.service.port, CODE).connect()
        self.addCleanup(box.close)
        await box.control()
        return box

    async def under_way(self, box: SimulatedBox) -> None:
        """Skips what the service sent before it got the box's last message."""
        reading = asyncio.create_task(box.control())
        await asyncio.sleep(0.05)
        self.service.set_spotify_logged_in(True)
        await reading


class Streams(SoundTest):
    async def test_tone_comes_with_its_tracks_and_end_in_line(self):
        await self.start(two_tracks)
        box = await self.box()
        box.ask(7, type="tone")
        box.credit(7, PLENTY)
        heard = await box.hear()
        self.assertEqual(heard.sound, b"\1\0\1\0" * 3000 + b"\2\0\2\0" * 2000)
        self.assertEqual(heard.streams, {7})
        self.assertEqual(
            heard.markers,
            [
                (0, {"type": "track", "index": 4, "offsetMs": 30000, "durationMs": 60000}),
                (12000, {"type": "track", "index": 5, "offsetMs": 0, "durationMs": 0}),
                (20000, {"type": "end"}),
            ],
        )
        await box.silence(0.1)

    async def test_no_more_sound_than_the_box_has_room_for(self):
        await self.start()
        box = await self.box()
        box.ask(1, type="tone")
        await box.silence(0.1)
        box.credit(1, 10000)
        first = (await box.hear(8192)).sound  # whole chunks of 4096 only
        await box.silence(0.1)
        box.credit(1, 3000)
        second = (await box.hear(4096)).sound
        await box.silence(0.1)
        numbers = [int.from_bytes((first + second)[i : i + 4], "little") for i in range(0, 12288, 4)]
        self.assertEqual(numbers, list(range(3072)))

    async def test_sound_that_is_sent_counts_as_playing(self):
        await self.start()
        box = await self.box()
        box.ask(1, type="tone")
        await box.silence(0.1)
        self.assertFalse(self.service.playing.is_playing())  # asked for, but nothing came
        box.credit(1, 4096)
        await box.hear(4096)
        self.assertTrue(self.service.playing.is_playing())

    async def test_new_stream_replaces_the_old_one(self):
        await self.start()
        box = await self.box()
        box.ask(1, type="tone")
        box.credit(1, PLENTY)
        await box.hear(8192)
        box.ask(2, type="tone")
        box.credit(1, PLENTY)  # crossed with the change: does not count for stream 2
        await self.under_way(box)
        await box.silence(0.1)
        box.credit(2, 8192)
        self.assertEqual((await box.hear(4096)).streams, {2})

    async def test_stopped_stream_falls_silent(self):
        await self.start(pace=Pace(start_speed=4, speed=1.1))
        box = await self.box()
        box.ask(1, type="tone")
        box.credit(1, PLENTY)
        await box.hear(8192)
        box.ask(1, type="stop")
        await self.under_way(box)
        await box.silence(0.2)

    async def test_stop_of_an_old_stream_leaves_the_new_one_alone(self):
        await self.start()
        box = await self.box()
        box.ask(1, type="tone")
        box.ask(2, type="tone")
        box.ask(1, type="stop")
        box.credit(2, 8192)
        self.assertEqual((await box.hear(8192)).streams, {2})

    async def test_stream_number_that_is_not_higher_closes_the_connection(self):
        for number in (3, 2, 0):
            with self.subTest(number):
                await self.start()
                box = await self.box()
                box.ask(3, type="tone")
                box.ask(number, type="tone")
                await box.closed()

    async def test_malformed_credit_closes_the_connection(self):
        await self.start()
        box = await self.box()
        box.send(0x22, b"\1", stream=1)
        await box.closed()

    async def test_box_that_connects_again_may_count_from_one_again(self):
        await self.start()
        for _ in range(2):
            box = await self.box()
            box.ask(1, type="tone")
            box.credit(1, 8192)
            await box.hear(8192)

    async def test_heartbeats_go_on_next_to_the_sound(self):
        await self.start(pace=Pace(start_speed=4, speed=1.1), heartbeat_s=0.05)
        box = await self.box()
        box.ask(1, type="tone")
        box.credit(1, PLENTY)
        types = [(await box.receive())[0] for _ in range(20)]
        self.assertIn(HEARTBEAT, types)
        self.assertGreater(len(set(types)), 1)

    async def test_source_that_fails_ends_only_the_stream(self):
        async def broken():
            yield b"\0" * 4096
            raise RuntimeError("no more sound")

        await self.start(broken)
        box = await self.box()
        with self.assertLogs("sanja_bridge", "ERROR"):
            box.ask(1, type="tone")
            box.credit(1, PLENTY)
            await box.hear(4096)
            await box.silence(0.05)
        self.service.set_spotify_logged_in(True)
        self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": True})


class Speed(SoundTest):
    async def test_half_a_second_comes_fast_and_the_rest_a_little_faster_than_it_plays(self):
        await self.start(pace=Pace())
        box = await self.box()
        box.ask(1, type="tone")
        box.credit(1, PLENTY)
        started = time.monotonic()
        await box.hear(SECOND // 2)
        half = time.monotonic() - started
        await box.hear(SECOND // 2)
        whole = time.monotonic() - started
        self.assertGreater(half, 0.08)
        self.assertLess(half, 0.3)
        self.assertGreater(whole - half, 0.40)
        self.assertLess(whole - half, 0.60)

    async def test_lost_time_is_not_made_up_with_a_burst(self):
        now = 0.0
        pace = Pace(start_speed=4, start_s=0.5, speed=1.0, clock=lambda: now).restarted()
        for _ in range(50):
            now += pace.delay()
            pace.passed(441)  # 10 ms each
        now += 60  # the box had no room for a while
        burst = 0
        while pace.delay() == 0:
            pace.passed(441)
            burst += 1
        self.assertLess(burst, 10)


class Tone(unittest.IsolatedAsyncioTestCase):
    async def test_thirty_minutes_in_tracks_of_a_minute(self):
        frames, tracks = 0, []
        async for item in tone():
            if isinstance(item, Track):
                self.assertEqual(frames, len(tracks) * 60 * 44100)
                tracks.append(item)
            else:
                self.assertLessEqual(len(item), 4096)
                self.assertEqual(len(item) % 4, 0)
                frames += len(item) // 4
        self.assertEqual(frames, 30 * 60 * 44100)
        self.assertEqual([track.index for track in tracks], list(range(30)))
        self.assertEqual({(track.offset_ms, track.duration_ms) for track in tracks}, {(0, 60000)})

    async def test_tone_has_no_jumps(self):
        # A jump would sound like a dropout.
        sound = b""
        async for item in tone(tracks=3, track_s=1):
            if isinstance(item, bytes):
                sound += item
        left = memoryview(sound).cast("h")[::2].tolist()
        right = memoryview(sound).cast("h")[1::2].tolist()
        self.assertEqual(left, right)
        self.assertGreater(max(left), 5000)
        self.assertLess(max(abs(a - b) for a, b in itertools.pairwise(left)), 1000)


class Reports(SoundTest):
    GOOD = {"heardMs": 65000, "bufferedMs": 1980, "lowestMs": 1500, "dropouts": 0, "silentMs": 0, "signal": -67}

    async def logged(self, box: SimulatedBox, *reports: dict) -> list[str]:
        with self.assertLogs("sanja_bridge", "INFO") as logs:
            for report in reports:
                box.ask(1, type="stats", **report)
            self.service.set_spotify_logged_in(True)
            box.ask(1, type="stop")
            await asyncio.sleep(0.05)
        return logs.output

    async def test_buffer_signal_and_dropouts_are_logged(self):
        await self.start()
        [line] = await self.logged(await self.box(), self.GOOD)
        self.assertTrue(line.startswith("INFO"))
        self.assertIn("heard 1:05 min, buffer 1980 ms (lowest 1500 ms), signal -67 dBm", line)
        self.assertIn("0 dropouts (0 ms) since the box started", line)

    async def test_new_dropouts_stand_out(self):
        await self.start()
        box = await self.box()
        worse = self.GOOD | {"dropouts": 2, "silentMs": 900}
        lines = await self.logged(box, self.GOOD, worse, worse)
        self.assertEqual([line.split(":")[0] for line in lines], ["INFO", "WARNING", "INFO"])
        self.assertIn("DROPOUT", lines[1])
        self.assertIn("2 dropouts (900 ms)", lines[1])

    async def test_dropouts_stay_known_when_the_box_connects_again(self):
        await self.start()
        await self.logged(await self.box(), self.GOOD | {"dropouts": 2})
        box = await self.box()
        lines = await self.logged(box, self.GOOD | {"dropouts": 2}, self.GOOD | {"dropouts": 1})
        # Fewer than before: the box was restarted and had one since.
        self.assertEqual([line.split(":")[0] for line in lines], ["INFO", "WARNING"])

    async def test_incomplete_report_is_ignored(self):
        await self.start()
        box = await self.box()
        lines = await self.logged(box, {}, self.GOOD | {"signal": "good"}, self.GOOD | {"heardMs": True}, self.GOOD)
        self.assertEqual(len(lines), 1)


if __name__ == "__main__":
    unittest.main()
