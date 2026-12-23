"""A Spotify Context through the whole bridge service, between a simulated Soloist and a simulated box."""

import asyncio
import json
import tempfile
import time
import unittest
from pathlib import Path

from simulated_soloist import Behaviour, SimulatedSoloist
from simulated_soloist.library import Track

from sanja_bridge.pace import Pace
from sanja_bridge.service import Service
from sanja_bridge.soloist import Soloist
from sanja_bridge.sound_pipe import SoundPipe

from .numbered_sound import NumberedPipe
from .simulated_box import CONTROL, MARKER, PATIENCE_S, SOUND, SimulatedBox

CODE = "ABCDEFGH2345"
SECOND = 44100 * 4  # bytes
PLENTY = 1000 * SECOND
ALBUM = "spotify:album:" + "Album".ljust(22, "0")
OTHER = "spotify:playlist:" + "Other".ljust(22, "0")


def make_tracks(name: str, count: int, duration_ms: int) -> list[Track]:
    return [Track(f"spotify:track:{name}{n}", f"{name} {n}", duration_ms) for n in range(count)]


class ContextTest(unittest.IsolatedAsyncioTestCase):
    async def start(self, behaviour: Behaviour | None = None, pace: Pace | None = None, track_ms: int = 60_000,
                    clock=time.monotonic):  # fmt: skip
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.sink = NumberedPipe(Path(directory.name) / "soloist.pcm")
        self.addCleanup(self.sink.stop)
        library = {ALBUM: make_tracks("album", 3, track_ms), OTHER: make_tracks("other", 3, track_ms)}
        self.soloist = SimulatedSoloist("Sanja Box", self.sink, behaviour or Behaviour(loading_s=0.1), library)
        self.sink.numbers.track_uri = lambda: self.soloist.current.uri
        await self.soloist.serve("127.0.0.1", 0)
        self.addAsyncCleanup(self.soloist.close)
        await self.start_service(pace, clock)
        self.box = await SimulatedBox(self.service.port, CODE).connect()
        self.addCleanup(self.box.close)
        async with asyncio.timeout(PATIENCE_S):
            while not (await self.box.control())["loggedIn"]:
                pass

    async def start_service(self, pace: Pace | None = None, clock=time.monotonic) -> None:
        self.service = Service(
            CODE,
            clock=clock,
            pace=pace or Pace(start_speed=20, speed=20),
            soloist=Soloist(f"ws://127.0.0.1:{self.soloist.port}"),
            pipe=SoundPipe(self.sink.path),
        )
        await self.service.start("127.0.0.1", 0)
        self.addAsyncCleanup(self.service.stop)

    def ask(self, stream: int = 1, context: str = ALBUM, index: int = 0, offset_ms: int = 0, credit: int = PLENTY):
        self.box.ask(stream, type="play", context=context, index=index, offsetMs=offset_ms)
        self.box.credit(stream, credit)

    async def play(self, stream: int = 1, context: str = ALBUM, index: int = 0, offset_ms: int = 0,
                   credit: int = PLENTY):  # fmt: skip
        """What the box does for a Card: it tells the bridge, then starts the Context through the Web API."""
        self.ask(stream, context, index, offset_ms, credit)
        await asyncio.sleep(0.05)
        await self.soloist.start(context, index, offset_ms)

    async def soloist_becomes(self, status: str) -> None:
        async with asyncio.timeout(PATIENCE_S):
            while self.soloist.status != status:
                await asyncio.sleep(0.01)

    def tracks_in(self, sound: bytes) -> list[tuple[str, int, int]]:
        return self.sink.numbers.tracks_in(sound)


class Start(ContextTest):
    async def test_context_plays_from_the_track_and_offset_the_box_asked_for(self):
        await self.start()
        await self.play(index=1, offset_ms=30_000)
        heard = await self.box.hear(SECOND)
        self.assertEqual(
            heard.markers, [(0, {"type": "track", "index": 1, "offsetMs": 30_000, "durationMs": 60_000})]
        )
        self.assertEqual(self.tracks_in(heard.sound), [("spotify:track:album1", 0, len(heard.sound) // 4)])
        self.assertEqual(heard.streams, {1})


    async def test_same_context_that_somebody_played_before_does_not_count_as_started(self):
        await self.start()
        await self.soloist.start(ALBUM, 0, 5000)
        await self.soloist_becomes("paused")
        self.ask(index=2, offset_ms=10_000)
        await self.box.silence(0.3)
        await self.soloist.start(ALBUM, 2, 10_000)
        heard = await self.box.hear(SECOND // 2)
        self.assertEqual([uri for uri, *_ in self.tracks_in(heard.sound)], ["spotify:track:album2"])
        self.assertEqual(heard.markers[0][1]["index"], 2)

    async def test_another_context_is_not_heard(self):
        await self.start()
        self.ask()
        await self.soloist.start(OTHER)
        await self.box.silence(0.5)
        await self.soloist.start(ALBUM)
        heard = await self.box.hear(SECOND // 2)
        self.assertEqual({uri for uri, *_ in self.tracks_in(heard.sound)}, {"spotify:track:album0"})

    async def test_silence_while_soloist_loads_is_left_out(self):
        await self.start(Behaviour(loading_s=0.4))
        self.sink.insert_silence.set()
        self.ask()
        await self.soloist.start(ALBUM)
        await self.soloist_becomes("playing")
        self.sink.insert_silence.clear()
        heard = await self.box.hear(SECOND // 2)
        self.assertLess(heard.sound.count(b"\0\0\0\0"), 4410)

    async def test_malformed_request_closes_the_connection(self):
        good = {"context": ALBUM, "index": 0, "offsetMs": 0}
        await self.start()
        for wrong in ({"context": "spotify:track:abc"}, {"context": 5}, {"index": -1}, {"offsetMs": None}):
            with self.subTest(wrong):
                box = await SimulatedBox(self.service.port, CODE).connect()
                self.addCleanup(box.close)
                box.ask(1, type="play", **(good | wrong))
                await box.closed()


class Pause(ContextTest):
    async def test_pausing_pauses_soloist_and_loses_or_repeats_nothing(self):
        await self.start()
        await self.play()
        sound = (await self.box.hear(SECOND)).sound
        for _ in range(3):
            self.box.ask(1, type="pause")
            await self.soloist_becomes("paused")
            sound += await self.rest()
            await self.box.silence(0.2)
            self.box.ask(1, type="resume")
            await self.soloist_becomes("playing")
            sound += (await self.box.hear(SECOND)).sound
        self.assertEqual(self.tracks_in(sound), [("spotify:track:album0", 0, len(sound) // 4)])

    async def rest(self) -> bytes:
        """What still comes until nothing has for a while."""
        sound = b""
        while True:
            try:
                async with asyncio.timeout(0.2):
                    type, _, payload = await self.box.receive_in_stream()
            except TimeoutError:
                return sound
            sound += payload if type == SOUND else b""

    async def test_nothing_is_lost_when_the_box_has_no_room_either(self):
        await self.start()
        await self.play(credit=SECOND)
        sound = await self.rest()
        self.assertEqual(self.soloist.status, "playing")
        self.box.ask(1, type="pause")
        await self.soloist_becomes("paused")
        self.box.credit(1, SECOND)
        sound += await self.rest()
        self.box.ask(1, type="resume")
        await self.soloist_becomes("playing")
        self.box.credit(1, PLENTY)
        sound += (await self.box.hear(SECOND)).sound
        self.assertEqual(self.tracks_in(sound), [("spotify:track:album0", 0, len(sound) // 4)])

    async def test_card_taken_off_before_soloist_plays_pauses_it_as_soon_as_it_does(self):
        await self.start(Behaviour(loading_s=0.3))
        await self.play()
        self.box.ask(1, type="pause")
        await self.soloist_becomes("paused")
        self.assertEqual(self.soloist.statuses, ["buffering", "playing", "paused"])
        sound = await self.rest()
        self.box.ask(1, type="resume")
        sound += (await self.box.hear(SECOND)).sound
        self.assertEqual(self.tracks_in(sound), [("spotify:track:album0", 0, len(sound) // 4)])


class TracksAndEnd(ContextTest):
    async def test_track_changes_are_in_line_with_the_sound(self):
        await self.start(track_ms=1500)
        await self.play(index=1, offset_ms=500)
        heard = await self.box.hear(2 * SECOND)
        self.assertEqual([marker["index"] for _, marker in heard.markers], [1, 2])
        at, marker = heard.markers[1]
        self.assertEqual((marker["offsetMs"], marker["durationMs"]), (0, 1500))
        (first, _, length), (second, start, _) = self.tracks_in(heard.sound)
        self.assertEqual((first, second, start), ("spotify:track:album1", "spotify:track:album2", 0))
        self.assertAlmostEqual(at, length * 4, delta=0.05 * SECOND)

    async def test_context_ends_before_autoplay_is_heard(self):
        await self.start(track_ms=1200)
        await self.play(index=2)
        heard = await self.box.hear()
        self.assertEqual(heard.markers[-1], (len(heard.sound), {"type": "end"}))
        self.assertEqual({uri for uri, *_ in self.tracks_in(heard.sound)}, {"spotify:track:album2"})
        self.assertAlmostEqual(len(heard.sound) / SECOND, 1.2, delta=0.05)
        await self.soloist_becomes("paused")
        await self.box.silence(0.2)

    async def test_context_ends_without_autoplay_too(self):
        await self.start(Behaviour(loading_s=0.05, autoplay=False), track_ms=1200)
        self.sink.insert_silence.set()
        await self.play(index=2)
        heard = await self.box.hear()
        self.assertEqual(heard.markers[-1], (len(heard.sound), {"type": "end"}))
        # On a busy computer the sink runs dry and fills up with silence, so only the Track itself is measured.
        runs = self.tracks_in(heard.sound)
        track = [(first, length) for uri, first, length in runs if uri]
        self.assertEqual({uri for uri, *_ in runs if uri}, {"spotify:track:album2"})
        self.assertEqual([first for first, _ in track], [sum(n for _, n in track[:at]) for at in range(len(track))])
        self.assertAlmostEqual(sum(length for _, length in track) / 44100, 1.2, delta=0.05)
        silence_at_end = runs[-1][2] / 44100 if not runs[-1][0] else 0
        self.assertLess(silence_at_end, 0.2)
        await self.box.silence(0.2)

    async def test_whole_context_is_heard_in_order(self):
        await self.start(track_ms=1000)
        await self.play()
        heard = await self.box.hear()
        self.assertEqual([marker.get("index") for _, marker in heard.markers], [0, 1, 2, None])
        self.assertEqual([uri[-1] for uri, *_ in self.tracks_in(heard.sound)], ["0", "1", "2"])
        self.assertAlmostEqual(len(heard.sound) / SECOND, 3, delta=0.1)


class Skipping(ContextTest):
    def skip(self, stream: int, to: str, heard: tuple[int, int] | None = None) -> None:
        """What the box does for Next and Prev."""
        place = {"heardIndex": heard[0], "heardMs": heard[1]} if heard else {}
        self.box.ask(stream, type="skip", to=to, **place)
        self.box.credit(stream, PLENTY)

    async def hear_stream(self, stream: int, bytes: int) -> tuple[list[tuple], list[tuple[str, int, int]]]:
        """The Track markers (index, offset) of this stream up to that much of its sound, and the Tracks in it."""
        sound, tracks = b"", []
        while len(sound) < bytes:
            type, number, payload = await self.box.receive_in_stream()
            if number != stream or type not in (SOUND, MARKER):
                continue
            if type == SOUND:
                sound += payload
            else:
                marker = json.loads(payload)
                tracks.append((marker.get("index"), marker.get("offsetMs")))
        return tracks, self.tracks_in(sound)

    async def test_next_is_heard_from_its_beginning(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        self.skip(2, "next", (0, 900))
        tracks, heard = await self.hear_stream(2, SECOND)
        self.assertEqual([index for index, _ in tracks], [1, 1])
        self.assertLess(tracks[-1][1], 300)
        self.assertEqual([(uri, first) for uri, first, _ in heard], [("spotify:track:album1", 0)])

    async def test_prev_goes_back_or_restarts_although_soloist_is_ahead(self):
        await self.start()
        await self.play(index=1)
        await self.box.hear(5 * SECOND)
        self.skip(2, "restart", (1, 3100))
        tracks, heard = await self.hear_stream(2, 5 * SECOND)
        self.assertEqual([index for index, _ in tracks], [1, 1])
        self.assertEqual({uri for uri, *_ in heard}, {"spotify:track:album1"})
        self.skip(3, "previous", (1, 2900))
        tracks, heard = await self.hear_stream(3, SECOND)
        self.assertEqual([index for index, _ in tracks], [0, 0])
        self.assertEqual({uri for uri, *_ in heard}, {"spotify:track:album0"})

    async def test_quick_presses_add_up(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        self.skip(2, "next", (0, 900))
        self.skip(3, "next")
        self.skip(4, "next")  # beyond the last one
        self.skip(5, "previous")
        self.skip(6, "next")
        tracks, heard = await self.hear_stream(6, SECOND)
        self.assertEqual({index for index, _ in tracks}, {2})
        self.assertEqual({uri for uri, *_ in heard}, {"spotify:track:album2"})

    async def test_next_on_the_last_track_goes_on_and_autoplay_is_not_heard(self):
        await self.start(track_ms=6000)
        await self.play(index=2)
        await self.box.hear(SECOND)
        self.skip(2, "next", (2, 4000))
        heard = await self.box.hear()
        tracks = [marker["index"] for _, marker in heard.markers if marker["type"] == "track"]
        self.assertEqual(set(tracks), {2})
        self.assertEqual({uri for uri, *_ in self.tracks_in(heard.sound)}, {"spotify:track:album2"})
        self.assertAlmostEqual(len(heard.sound) / SECOND, 2, delta=0.3)

    async def test_prev_after_soloist_is_through_with_the_context(self):
        """The box still hears the last two seconds."""
        await self.start(track_ms=1500)
        await self.play(index=2)
        await self.box.hear()
        await self.soloist_becomes("paused")
        self.skip(2, "previous", (2, 1000))
        tracks, heard = await self.hear_stream(2, SECOND)
        self.assertEqual({index for index, _ in tracks}, {1})
        self.assertEqual({uri for uri, *_ in heard}, {"spotify:track:album1"})

    async def test_skips_after_soloist_has_gone_on_to_autoplay_stay_in_the_context(self):
        """The box still hears the last Track then."""
        for is_a_context in (False, True):
            for to, index in (("next", 2), ("previous", 1)):
                with self.subTest(is_a_context=is_a_context, to=to):
                    await self.start(Behaviour(loading_s=0.05, autoplay_is_a_context=is_a_context), track_ms=1500)
                    await self.play(index=2)
                    await self.box.hear()
                    self.skip(2, to, (2, 700))
                    tracks, heard = await self.hear_stream(2, SECOND // 2)
                    self.assertEqual({index for index, _ in tracks}, {index})
                    self.assertEqual({uri for uri, *_ in heard}, {f"spotify:track:album{index}"})

    async def test_skip_during_a_pause_plays(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        self.box.ask(1, type="pause")
        await self.soloist_becomes("paused")
        self.skip(2, "next", (0, 900))
        _, heard = await self.hear_stream(2, SECOND)
        self.assertEqual([(uri, first) for uri, first, _ in heard], [("spotify:track:album1", 0)])

    async def test_skip_that_gets_stuck_is_noticed_and_plays_after_all(self):
        await self.start(Behaviour(loading_s=0.05, stuck_skips=[1]))
        await self.play()
        await self.box.hear(SECOND)
        started = asyncio.get_running_loop().time()
        self.skip(2, "next", (0, 900))
        tracks, heard = await self.hear_stream(2, SECOND)
        self.assertLess(asyncio.get_running_loop().time() - started, 4.5)
        self.assertEqual({index for index, _ in tracks}, {1})
        self.assertEqual({uri for uri, *_ in heard}, {"spotify:track:album1"})

    async def test_after_a_skip_that_is_never_carried_out_the_context_starts_again_where_it_was_to_go(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)

        async def nothing(message: dict) -> None:
            pass

        self.soloist._do_skip_next = nothing
        self.skip(2, "next", (0, 900))
        async with asyncio.timeout(8):
            while True:
                type, stream, payload = await self.box.receive_in_stream()
                self.assertFalse(type == SOUND and stream == 2)
                if type == CONTROL and stream == 2:
                    break
        self.assertEqual(json.loads(payload), {"type": "lost"})
        self.box.ask(2, type="stop")  # after the box's 10 s
        await self.soloist_becomes("paused")
        await self.play(stream=3, index=1)
        tracks, heard = await self.hear_stream(3, SECOND)
        self.assertEqual(tracks, [(1, 0)])
        self.assertEqual({uri for uri, *_ in heard}, {"spotify:track:album1"})

    async def test_malformed_skip_closes_the_connection(self):
        await self.start()
        for wrong in ({"to": "there"}, {"to": "next", "heardIndex": 1}, {"to": "next", "heardIndex": -1, "heardMs": 0}):
            with self.subTest(wrong):
                box = await SimulatedBox(self.service.port, CODE).connect()
                self.addCleanup(box.close)
                box.ask(1, type="skip", **wrong)
                await box.closed()

    async def test_skip_of_nothing_is_answered_with_lost(self):
        await self.start()
        self.skip(1, "next")
        self.assertEqual(await self.box.control_in_stream(), (1, {"type": "lost"}))


class Switching(ContextTest):
    async def test_stopping_pauses_soloist(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        self.box.ask(1, type="stop")
        await self.soloist_becomes("paused")

    async def test_other_context_replaces_the_first_without_a_rest_of_it(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        await self.play(stream=2, context=OTHER, index=1)
        sound = b""
        while len(sound) < SECOND:
            type, stream, payload = await self.box.receive_in_stream()
            if type == SOUND and stream == 2:
                sound += payload
        self.assertEqual({uri for uri, *_ in self.tracks_in(sound)}, {"spotify:track:other1"})

    async def test_box_that_goes_away_pauses_soloist(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        self.box.close()
        await self.soloist_becomes("paused")


def hurried_clock() -> float:
    """As fast as the sound of these tests."""
    return time.monotonic() * 20


class Interruption(ContextTest):
    async def hear_tracks(self, seconds: float):
        """Until that much sound that is not silent has come: the Tracks in it, the markers with their places, and
        all of the sound."""
        sound, markers = b"", []
        while True:
            heard = await self.box.hear(1)
            markers += [(len(sound) + at, marker) for at, marker in heard.markers]
            sound += heard.sound
            runs = [run for run in self.tracks_in(sound) if run[0]]
            if sum(length for *_, length in runs) >= seconds * 44100:
                return runs, markers, sound

    async def test_hanging_soloist_goes_on_where_it_stopped_with_nothing_lost_or_repeated(self):
        for silence in (True, False):
            with self.subTest(silence=silence):
                await self.start(Behaviour(loading_s=0.05, stalls=[[1, 1000]]), clock=hurried_clock)
                if silence:
                    self.sink.insert_silence.set()
                await self.play(offset_ms=10_000)
                runs, markers, sound = await self.hear_tracks(2)
                heard = 0
                for uri, first, length in runs:
                    self.assertEqual((uri, first), ("spotify:track:album0", heard))
                    heard += length
                before = self.tracks_in(sound[: markers[1][0]])
                self.assertEqual(sum(length for uri, _, length in before if uri), 1024 * 44)  # whole chunks of a second
                # On a busy computer Soloist's sound comes late and the sink fills up with silence in between. That
                # counts for the place, as the bridge cannot tell it from a silent part of the Track.
                while not before[-1][0]:
                    before.pop()
                stopped = sum(length for *_, length in before)
                self.assertEqual([marker["index"] for _, marker in markers], [0, 0])
                self.assertEqual(markers[0][1]["offsetMs"], 10_000)
                self.assertAlmostEqual(markers[1][1]["offsetMs"], 10_000 + stopped / 44.1, delta=1)

    async def test_next_track_that_stays_silent_is_started_again(self):
        await self.start(Behaviour(loading_s=0.05, silent_track_ends=[1]), track_ms=20_000, clock=hurried_clock)
        await self.play(offset_ms=19_000)
        runs, markers, _ = await self.hear_tracks(1.5)
        self.assertEqual([uri for uri, *_ in runs], ["spotify:track:album0", "spotify:track:album1"])
        self.assertEqual([marker["index"] for _, marker in markers], [0, 1, 1])
        # The simulated Tracks may be a chunk longer than they say.
        self.assertAlmostEqual(markers[-1][1]["offsetMs"], 0, delta=1024 / 44.1)

    async def test_soloist_that_keeps_hanging_is_left_to_the_box(self):
        await self.start(Behaviour(loading_s=0.05, stalls=[[1, 1000], [1, 1000]]), clock=hurried_clock)
        await self.play()
        await self.box.hear(SECOND)
        self.sink.insert_silence.set()
        async with asyncio.timeout(PATIENCE_S):
            while self.soloist.statuses.count("playing") < 2:
                await self.box.receive_in_stream()
        with self.assertRaises(TimeoutError):  # until nothing comes any more
            while True:
                async with asyncio.timeout(0.5):
                    await self.box.receive_in_stream()
        self.assertEqual(self.soloist.statuses, ["buffering", "playing"] * 2)
        self.box.ask(1, type="stop")  # after its 10 s
        await self.soloist_becomes("paused")
        self.sink.insert_silence.clear()
        await self.play(stream=2, offset_ms=1000)
        heard = await self.box.hear(SECOND)
        self.assertEqual(heard.markers[0][1]["offsetMs"], 1000)

    async def test_pause_in_a_spotify_app_is_left_to_the_box(self):
        await self.start(clock=hurried_clock)
        await self.play()
        await self.box.hear(SECOND)
        await self.soloist.press("pause")
        await self.soloist_becomes("paused")
        with self.assertRaises(TimeoutError):  # until nothing comes any more
            while True:
                async with asyncio.timeout(0.5):
                    await self.box.receive_in_stream()
        await asyncio.sleep(1)  # 20 s for the bridge
        self.assertEqual(self.soloist.statuses, ["buffering", "playing", "paused"])

    async def test_context_that_begins_after_the_box_gave_up_is_paused_and_not_heard(self):
        await self.start()
        self.ask()
        self.box.ask(1, type="stop")
        await self.box.silence(0.1)
        await self.soloist.start(ALBUM)
        await self.soloist_becomes("paused")
        await self.box.silence(0.2)

    async def test_context_starts_again_at_the_position_after_the_link_was_lost(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        self.box.close()
        await self.soloist_becomes("paused")
        self.box = await SimulatedBox(self.service.port, CODE).connect()
        self.addCleanup(self.box.close)
        await self.box.silence(0.2)
        await self.play(stream=2, offset_ms=800)
        heard = await self.box.hear(SECOND)
        self.assertEqual(heard.markers[0][1], {"type": "track", "index": 0, "offsetMs": 800, "durationMs": 60_000})


class Around(ContextTest):
    async def test_context_that_starts_somewhere_else_is_heard_without_a_position(self):
        await self.start(Behaviour(loading_s=0.05, ignores_offset=["album"]))
        await self.play(index=1, offset_ms=30_000)
        heard = await self.box.hear(SECOND)
        self.assertEqual(heard.markers, [])
        self.assertEqual({uri for uri, *_ in self.tracks_in(heard.sound)}, {"spotify:track:album0"})

    async def test_box_learns_that_a_paused_context_is_gone_with_its_soloist(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        self.box.ask(1, type="pause")
        await self.soloist_becomes("paused")
        await self.soloist.close()  # as an update at night does
        messages = [await self.box.control_in_stream() for _ in range(2)]
        self.assertIn((1, {"type": "lost"}), messages)

    async def test_box_learns_when_soloist_is_away_and_back(self):
        await self.start()
        port = self.soloist.port
        await self.soloist.close()
        self.assertEqual(await self.box.control(), {"type": "spotify", "loggedIn": False})
        self.soloist = SimulatedSoloist("Sanja Box", self.sink, Behaviour(loading_s=0.05), self.soloist.library)
        await self.soloist.serve("127.0.0.1", port)
        self.addAsyncCleanup(self.soloist.close)
        self.assertEqual(await self.box.control(), {"type": "spotify", "loggedIn": True})
        await self.play()
        await self.box.hear(SECOND)

    async def test_new_pipe_after_a_restart_of_pulseaudio_is_used(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        self.box.ask(1, type="stop")
        await self.soloist_becomes("paused")
        self.sink.restart()
        async with asyncio.timeout(PATIENCE_S):
            while self.sink.pipe_bytes != 4096:
                await asyncio.sleep(0.01)
        await self.play(stream=2)
        await self.box.hear(SECOND)


class SpotifyApp(ContextTest):
    """Whatever happens in a Spotify app, the box plays only what a Card started."""

    async def test_music_nobody_asked_for_is_paused(self):
        await self.start()
        await self.soloist.start(OTHER)
        await self.soloist_becomes("paused")
        await self.box.silence(0.3)

    async def test_music_is_paused_without_a_box_too(self):
        await self.start()
        self.box.close()
        await self.soloist.start(OTHER)
        await self.soloist_becomes("paused")

    async def test_music_that_plays_when_the_service_starts_is_paused(self):
        await self.start()
        await self.service.stop()
        await self.soloist.start(OTHER)
        await self.soloist_becomes("playing")
        await asyncio.sleep(0.2)
        self.assertEqual(self.soloist.status, "playing")
        await self.start_service()
        await self.soloist_becomes("paused")

    async def test_whoever_keeps_pressing_play_gets_an_answer_only_now_and_then(self):
        await self.start()
        await self.soloist.start(OTHER)
        await self.soloist_becomes("paused")
        for _ in range(5):
            await self.soloist.press("play")
            await asyncio.sleep(0.1)
        self.assertEqual(self.soloist.statuses.count("paused"), 1)
        await self.soloist_becomes("paused")

    async def test_start_that_nobody_waits_for_any_more_is_paused(self):
        """The box has given up on it, but Spotify carries it out all the same."""
        await self.start(Behaviour(loading_s=0.2))
        self.ask()
        await self.soloist.start(ALBUM)
        self.box.ask(1, type="stop")
        await self.soloist_becomes("paused")
        await self.box.silence(0.2)

    async def test_what_plays_while_the_box_waits_is_paused_once_it_stops_waiting(self):
        await self.start()
        self.ask()
        await self.soloist.start(OTHER)
        await asyncio.sleep(0.3)
        self.assertEqual(self.soloist.status, "playing")  # a pause might hit the box's own start
        self.box.ask(1, type="stop")
        await self.soloist_becomes("paused")

    async def test_another_context_while_the_card_plays_is_a_takeover(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        await self.soloist.start(OTHER)
        self.assertEqual(await self.box.control_in_stream(), (1, {"type": "lost", "reason": "takeover"}))
        await self.soloist_becomes("paused")
        self.assertEqual(self.soloist.current.uri, "spotify:track:other0")
        await self.box.silence(0.2)

    async def test_another_device_while_the_card_is_paused_is_a_takeover(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        self.box.ask(1, type="pause")
        await self.soloist_becomes("paused")
        await self.soloist.take_over()
        self.assertEqual(await self.box.control_in_stream(), (1, {"type": "lost", "reason": "takeover"}))

    async def test_after_a_takeover_only_a_new_start_brings_the_card_back(self):
        await self.start()
        await self.play()
        await self.box.hear(SECOND)
        await self.soloist.take_over()
        await self.box.control_in_stream()
        await self.soloist.start(ALBUM)  # somebody moves it back to the bridge
        await self.soloist_becomes("paused")
        self.box.ask(1, type="resume")
        await self.box.silence(0.3)
        self.assertEqual(self.soloist.status, "paused")
        await self.play(stream=2, index=1)
        heard = await self.box.hear(SECOND)
        self.assertEqual((heard.streams, heard.markers[0][1]["index"]), ({2}, 1))

    async def test_volume_is_set_back(self):
        await self.start()
        await self.play()
        for volume in (30, 0, 30):
            await self.soloist.press("set_volume", volume=volume)
            async with asyncio.timeout(PATIENCE_S):
                while self.soloist.volume != 100:
                    await asyncio.sleep(0.01)
        await self.box.hear(SECOND)

    async def test_going_back_within_the_cards_context_is_no_takeover(self):
        await self.start()
        await self.play(index=1)
        await self.box.hear(SECOND)
        await self.soloist.press("skip_prev")
        heard = await self.box.hear(2 * SECOND)
        self.assertEqual([marker["index"] for _, marker in heard.markers], [0])

    async def test_pause_in_the_app_lasts_until_somebody_presses_play(self):
        await self.start()
        await self.play()
        sound = (await self.box.hear(SECOND)).sound
        await self.soloist.press("pause")
        await asyncio.sleep(0.5)
        self.assertEqual(self.soloist.status, "paused")
        self.box.ask(1, type="pause")  # what the box does once nothing comes any more
        self.box.ask(1, type="resume")
        await self.soloist_becomes("playing")
        sound += (await self.box.hear(SECOND)).sound
        self.assertEqual(self.tracks_in(sound), [("spotify:track:album0", 0, len(sound) // 4)])


if __name__ == "__main__":
    unittest.main()
