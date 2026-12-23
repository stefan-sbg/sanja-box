"""The bridge's decisions for one Context, for what the simulated Soloist does not do: other orders of events, Soloist's oddities."""

import unittest

from sanja_bridge.context_playback import ContextPlayback, Phase, Start
from sanja_bridge.soloist import Soloist
from sanja_bridge.sound import Track

ALBUM = "spotify:album:" + "Album".ljust(22, "0")
OTHER = "spotify:playlist:" + "Other".ljust(22, "0")
BLOCK_MS = 10
BLOCK = b"\1\0\1\0" * 441


def item(name: str, duration_ms: int = 10_000) -> dict:
    decorations = {"playback": {"duration_ms": duration_ms}} if duration_ms else {}
    return {"uri": f"spotify:track:{name}", "entity_type": "track", "decorations": decorations}


class CommandedSoloist(Soloist):
    """Without a connection: records the commands and gets its events from the test."""

    def __init__(self):
        super().__init__("")
        self.commands: list[str] = []
        self.seeks: list[int] = []

    def send(self, command: str, **fields) -> None:
        self.commands.append(command)
        if command == "seek":
            self.seeks.append(fields["position_ms"])


class ContextPlaybackTest(unittest.TestCase):
    def setUp(self):
        self.soloist = CommandedSoloist()
        self.soloist.reported.update({"type": "auth_state", "logged_in": True})
        self.playback: ContextPlayback | None = None
        self.now = 0.0

    def event(self, type: str, **fields) -> None:
        self.soloist.reported.update({"type": type, **fields})
        if self.playback:
            self.playback.reported(type)

    def state(self, status: str, track: str, context: str = ALBUM, position_ms: int = 0, active: bool = True,
              duration_ms: int = 10_000) -> None:  # fmt: skip
        self.event("playback_state", status=status, is_active=active, context={"uri": context},
                   item=item(track, duration_ms), position={"position_ms": position_ms})  # fmt: skip

    def queue(self, *upcoming: tuple[str, str], previous: str = "") -> None:
        """previous: the Tracks before, last one first."""
        entries = [{"uid": track, "source": source, "item": item(track)} for track, source in upcoming]
        before = [{"uid": track, "source": "context", "item": item(track)} for track in previous]
        self.event("queue_changed", previous=before, upcoming=entries)

    def ask(self, index: int = 0, offset_ms: int = 0) -> None:
        self.lost = 0
        self.takeovers = 0
        self.playback = ContextPlayback(Start(ALBUM, index, offset_ms), self.soloist, self.lose, lambda: self.now)

    def lose(self, taken_over: bool) -> None:
        self.lost += 1
        self.takeovers += taken_over

    def play(self, track: str = "a", index: int = 0, position_ms: int = 0, duration_ms: int = 10_000) -> None:
        """The Context plays, after a start as it should be."""
        self.ask(index, position_ms)
        self.state("buffering", track, position_ms=position_ms, duration_ms=duration_ms)
        self.state("playing", track, position_ms=position_ms, duration_ms=duration_ms)

    def sound(self, ms: int) -> None:
        for _ in range(ms // BLOCK_MS):
            self.now += BLOCK_MS / 1000
            self.playback.captured(BLOCK)

    def silence(self, ms: int) -> None:
        for _ in range(ms // BLOCK_MS):
            self.now += BLOCK_MS / 1000
            self.playback.captured(bytes(len(BLOCK)))

    def no_data(self, ms: int) -> None:
        for _ in range(ms // 300):
            self.now += 0.3
            self.playback.pipe_stayed_empty()

    def pipe_stays_empty(self, seconds: float) -> None:
        self.playback.pipe_is_empty()
        self.now += seconds
        self.playback.pipe_is_empty()

    def out(self) -> list:
        """What the box gets: Tracks, and the milliseconds of sound between them."""
        items: list = []
        while (part := self.playback.take()) is not None:
            if isinstance(part, Track):
                items.append(part)
                continue
            ms = len(part) / 4 / 44.1
            if items and isinstance(items[-1], float):
                items[-1] += ms
            else:
                items.append(ms)
        return [round(part) if isinstance(part, float) else part for part in items]


class Beginning(ContextPlaybackTest):
    def test_reports_from_before_the_start_do_not_count(self):
        self.state("playing", "a")
        self.ask(index=2)
        self.assertEqual(self.soloist.commands, ["pause"])
        self.state("playing", "a")  # sent before the pause arrived
        self.sound(100)
        self.assertEqual(self.out(), [])
        self.state("paused", "a")
        self.state("buffering", "c")
        self.state("playing", "c", position_ms=500)
        self.assertEqual(self.out(), [Track(2, 500, 10_000)])

    def test_soloist_that_was_told_to_go_on_a_moment_ago_does_not_count_either(self):
        self.state("paused", "a")
        self.soloist.play()
        self.ask()
        self.state("playing", "a")
        self.assertEqual(self.out(), [])

    def test_other_device_is_left_alone(self):
        self.state("playing", "a", active=False)
        self.ask()
        self.assertEqual(self.soloist.commands, [])

    def test_sound_that_comes_before_the_report_is_kept(self):
        self.ask()
        self.sound(50)
        self.state("buffering", "a")
        self.sound(10)  # was in the pipe before
        self.pipe_stays_empty(0.1)
        self.sound(30)
        self.state("playing", "a")
        self.sound(20)
        self.assertEqual(self.out(), [Track(0, 0, 10_000), 50])

    def test_without_a_gap_sound_that_comes_before_the_report_may_be_old(self):
        """PulseAudio may refill the pipe at once, so it may never be seen empty."""
        self.ask()
        self.state("buffering", "a")
        self.sound(300)
        self.state("playing", "a")
        self.sound(100)
        self.assertEqual(self.out(), [Track(0, 0, 10_000), 100])

    def test_no_track_is_claimed_if_spotify_ignored_the_start(self):
        """Then nobody knows which Track plays, and the box is to keep the Position it has."""
        self.ask(index=2, offset_ms=8000)
        self.state("buffering", "a")
        self.state("playing", "a")
        self.queue(("b", "context"))
        self.sound(9900)
        self.event("track_changed", item=item("b"))
        self.sound(200)
        self.assertEqual(self.out(), [10_100])

    def test_start_may_be_a_little_beside_the_offset(self):
        self.ask(index=2, offset_ms=8000)
        self.state("playing", "c", position_ms=7000)
        self.sound(100)
        self.assertEqual(self.out(), [Track(2, 7000, 10_000), 100])

    def test_context_on_another_device_does_not_count(self):
        self.ask()
        self.state("playing", "a", active=False)
        self.sound(100)
        self.assertEqual(self.out(), [])

    def test_context_that_begins_while_the_box_is_paused_is_paused(self):
        self.ask()
        self.playback.pause()
        self.assertEqual(self.soloist.commands, [])
        self.state("playing", "a")
        self.assertEqual(self.soloist.commands[-1], "pause")

    def test_nobody_else_can_resume_while_the_box_is_paused(self):
        self.play()
        self.playback.pause()
        self.state("paused", "a")
        self.soloist.commands.clear()
        self.state("playing", "a")
        self.assertEqual(self.soloist.commands, ["pause"])

    def test_context_the_box_is_done_with_is_paused(self):
        self.play()
        self.soloist.commands.clear()
        self.playback.close()
        self.assertEqual(self.soloist.commands, ["pause"])

    def test_silence_while_soloist_loads_is_left_out(self):
        self.play()
        self.sound(100)
        self.state("buffering", "a", position_ms=100)
        self.silence(200)
        self.state("playing", "a", position_ms=100)
        self.sound(100)
        self.assertEqual(self.out(), [Track(0, 0, 10_000), 200])

    def test_silence_before_the_first_sound_is_left_out(self):
        self.play(position_ms=9000)
        self.silence(200)
        self.sound(100)
        self.silence(50)  # from here on it may be music
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 150])

    def test_long_silence_at_the_beginning_is_music(self):
        self.play()
        self.silence(3000)
        self.assertEqual(self.out(), [Track(0, 0, 10_000), 2000])

    def test_context_may_be_named_with_its_owner(self):
        self.ask()
        self.state("playing", "a", context="spotify:user:somebody:" + ALBUM.removeprefix("spotify:"))
        self.assertEqual(self.playback.phase, Phase.PLAYING)


    def test_silence_before_the_first_sound_after_a_pause_is_left_out(self):
        """Soloist says that it plays a moment before PulseAudio has its sound again."""
        self.play()
        self.sound(300)
        self.playback.pause()
        self.state("paused", "a", position_ms=500)
        self.sound(100)  # was under way
        self.silence(50)
        self.playback.resume()
        self.state("playing", "a", position_ms=500)
        self.silence(20)
        self.sound(100)
        self.silence(30)  # music again
        self.state("playing", "a", position_ms=600)  # no news
        self.silence(30)
        self.assertEqual(self.out(), [Track(0, 0, 10_000), 560])


class Tracks(ContextPlaybackTest):
    def test_change_is_placed_where_the_track_before_ends(self):
        self.play(position_ms=9000)
        self.queue(("b", "context"))
        self.sound(800)
        self.event("track_changed", item=item("b"))
        self.sound(500)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000, Track(1, 0, 10_000), 300])

    def test_somebody_skips_in_a_spotify_app(self):
        self.play()
        self.sound(1000)
        self.event("track_changed", item=item("b"))
        self.sound(100)
        self.assertEqual(self.out(), [Track(0, 0, 10_000), 1000, Track(1, 0, 10_000), 100])

    def test_somebody_goes_to_another_track_in_a_spotify_app(self):
        """The box counts on from there, or it would keep a Position that does not exist."""
        for track, index in (("c", 2), ("b", 1), ("e", 4), ("g", 6)):
            for queue_first in (False, True):
                with self.subTest(track, queue_first=queue_first):
                    self.setUp()
                    self.play("d", index=3)
                    self.queue(*((name, "context") for name in "efgh"), previous="cba")
                    self.sound(1000)
                    if queue_first:
                        at = "abcdefgh".index(track)
                        self.queue(*((name, "context") for name in "abcdefgh"[at + 1:]), previous="abcdefgh"[:at][::-1])
                    self.event("track_changed", item=item(track))
                    self.assertEqual(self.out()[-1], Track(index, 0, 10_000))

    def test_next_track_that_was_there_before_too(self):
        self.play("b", index=1)
        self.queue(("a", "context"), previous="a")
        self.sound(1000)
        self.queue(previous="ba")
        self.event("track_changed", item=item("a"))
        self.assertEqual(self.out()[-1], Track(2, 0, 10_000))

    def test_track_that_is_reported_twice_counts_once(self):
        self.play()
        self.event("track_changed", item=item("a"))
        self.sound(1000)
        self.event("track_changed", item=item("a"))
        self.state("playing", "a")
        self.assertEqual(self.out(), [Track(0, 0, 10_000), 1000])

    def test_same_track_twice_in_a_row_counts_twice(self):
        self.play(position_ms=9000)
        self.sound(900)
        self.event("track_changed", item=item("a"))
        self.state("playing", "a")
        self.sound(200)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000, Track(1, 0, 10_000), 100])

    def test_duration_that_is_known_later_is_passed_on(self):
        self.play(duration_ms=0)
        self.sound(1000)
        self.state("playing", "a")
        self.assertEqual(self.out(), [Track(0, 0, 0), 1000, Track(0, 1000, 10_000)])


class End(ContextPlaybackTest):
    def test_sound_after_the_last_track_waits_until_it_is_clear_what_it_is(self):
        self.play(position_ms=9000)
        self.queue(("x", "autoplay"))
        self.sound(1300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000])
        self.event("track_changed", item=item("x"))
        self.assertEqual(self.playback.phase, Phase.OVER)
        self.assertEqual(self.out(), [])
        self.assertEqual(self.soloist.commands[-1], "pause")

    def test_silence_that_was_left_out_may_have_been_music(self):
        self.play(position_ms=9000)
        self.queue(("x", "autoplay"))
        self.silence(200)  # then only 800 ms are left
        self.sound(700)
        self.event("track_changed", item=item("x"))
        self.sound(300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 800])

    def test_sound_flows_on_once_the_duration_has_proved_wrong(self):
        self.play(position_ms=9900)
        self.queue(("x", "autoplay"))
        self.sound(1200)
        self.sound(50)
        self.assertEqual(self.out(), [Track(0, 9900, 10_000), 1250])

    def test_silence_left_out_in_an_earlier_track_does_not_shorten_the_last(self):
        self.play(position_ms=9000)
        self.silence(200)
        self.sound(1000)
        self.event("track_changed", item=item("b"))
        self.queue(("x", "autoplay"))
        self.sound(9900)
        self.event("track_changed", item=item("x"))
        self.sound(300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000, Track(1, 0, 10_000), 10_000])

    def test_last_track_that_is_longer_than_it_should_be_goes_on(self):
        self.play(position_ms=9000)
        self.queue(("x", "autoplay"))
        self.sound(3000)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 3000])

    def test_queue_that_is_reported_before_the_track(self):
        self.play(position_ms=9000)
        self.queue(("x", "autoplay"), ("y", "autoplay"))
        self.sound(900)
        self.queue(("y", "autoplay"))
        self.event("track_changed", item=item("x"))
        self.sound(300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000])
        self.assertEqual(self.playback.phase, Phase.OVER)

    def test_another_context_after_the_last_track_is_the_end(self):
        self.play(position_ms=9000)
        self.queue()
        self.sound(900)
        self.state("playing", "x", context=OTHER)
        self.sound(300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000])
        self.assertEqual(self.playback.phase, Phase.OVER)

    def test_track_of_another_context_that_is_reported_before_the_context_is_the_end(self):
        """No Track after the last one is claimed."""
        self.play(position_ms=9000)
        self.queue()
        self.sound(900)
        self.event("track_changed", item=item("x"))
        self.state("playing", "x", context=OTHER)
        self.sound(300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000])
        self.assertEqual((self.playback.phase, self.lost), (Phase.OVER, 0))

    def test_paused_just_before_the_end_goes_on_there(self):
        self.play(position_ms=9000)
        self.queue(("x", "autoplay"))
        self.sound(800)
        self.playback.pause()
        self.state("paused", "a", position_ms=9900)
        self.playback.nothing_captured()
        self.assertEqual(self.playback.phase, Phase.PLAYING)
        self.playback.resume()
        self.assertEqual(self.soloist.commands[-2:], ["pause", "play"])

    def test_soloist_that_was_through_when_the_box_paused_is_not_told_to_go_on(self):
        self.play(position_ms=9000)
        self.queue()
        self.sound(800)
        self.playback.pause()
        self.state("paused", "a", position_ms=0)
        self.playback.resume()
        self.assertEqual(self.soloist.commands[-1], "pause")
        self.sound(200)
        self.playback.nothing_captured()
        self.assertEqual(self.playback.phase, Phase.OVER)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000])

    def test_pause_in_the_middle_is_not_the_end(self):
        self.play()
        self.queue()
        self.sound(800)
        self.state("paused", "a", position_ms=800)
        self.playback.nothing_captured()
        self.assertEqual(self.playback.phase, Phase.PLAYING)


class Hanging(ContextPlaybackTest):
    """Soloist claims to play, but nothing is to be heard."""

    def test_five_seconds_of_silence_set_it_going_again_where_the_silence_began(self):
        self.play(position_ms=2000)
        self.sound(1000)
        self.silence(4900)
        self.assertEqual(self.soloist.seeks, [])
        self.silence(200)
        self.assertEqual(self.soloist.seeks, [3000])
        self.event("position_sync", position={"position_ms": 3000})
        self.sound(500)
        track, heard, again, rest = self.out()
        self.assertEqual((track, again, rest), (Track(0, 2000, 10_000), Track(0, 3000, 10_000), 500))
        self.assertAlmostEqual(heard, 6000, delta=20)

    def test_no_data_at_all_counts_like_silence(self):
        self.play()
        self.sound(1000)
        self.silence(2000)
        self.no_data(3300)
        self.assertEqual(self.soloist.seeks, [1000])

    def test_place_is_exact_when_the_sound_breaks_off_within_a_block(self):
        self.play()
        self.sound(1000)
        self.playback.captured(BLOCK[: 4 * 221] + bytes(4 * 220))  # 5 ms of each
        self.silence(5100)
        self.assertEqual(self.soloist.seeks, [1005])

    def test_it_is_tried_once_and_the_silence_after_it_is_not_passed_on(self):
        self.play()
        self.sound(1000)
        self.silence(5100)
        self.event("command_result", command="seek")
        self.out()
        self.silence(60_000)
        self.no_data(60_000)
        self.assertEqual(self.soloist.seeks, [1000])
        self.assertEqual(self.out(), [])

    def test_sound_that_comes_back_later_is_heard_and_may_hang_again(self):
        self.play()
        self.sound(1000)
        self.silence(5100)
        self.event("command_result", command="seek")
        self.silence(3000)
        self.out()
        self.sound(1000)
        self.assertEqual(self.out(), [1000])
        self.silence(5100)
        self.assertEqual(self.soloist.seeks, [1000, 2000])

    def test_sound_from_before_the_jump_is_not_heard_twice(self):
        self.play()
        self.sound(1000)
        self.silence(5100)
        self.out()
        self.sound(100)  # it recovers by itself just then, but the jump goes back to before this
        self.assertEqual(self.out(), [])
        self.event("command_result", command="seek")
        self.sound(200)
        self.assertEqual(self.out(), [200])

    def test_sound_goes_on_if_soloist_refuses_to_jump(self):
        self.play()
        self.sound(1000)
        self.silence(5100)
        self.out()
        self.event("error", message="no")
        self.sound(200)
        self.assertEqual(self.out(), [200])

    def test_track_that_never_sounds_starts_from_its_beginning(self):
        """spotify/soloist#15."""
        self.play(position_ms=9000)
        self.queue(("b", "context"))
        self.sound(1000)
        self.event("track_changed", item=item("b"))
        self.silence(5100)
        self.assertEqual(self.soloist.seeks, [0])
        self.event("command_result", command="seek")
        self.sound(100)
        self.assertEqual(self.out()[-2:], [Track(1, 0, 10_000), 100])

    def test_context_that_begins_silent_starts_where_it_was_asked_to(self):
        self.play(position_ms=3000)
        self.silence(5100)
        self.assertEqual(self.soloist.seeks, [3000])

    def test_nobody_is_set_going_while_loading_or_paused(self):
        self.play()
        self.sound(1000)
        self.state("buffering", "a", position_ms=1000)
        self.silence(20_000)
        self.no_data(20_000)
        self.state("paused", "a", position_ms=1000)
        self.no_data(20_000)
        self.state("playing", "a", position_ms=1000)
        self.playback.pause()
        self.no_data(20_000)
        self.silence(20_000)
        self.assertEqual(self.soloist.seeks, [])

    def test_pause_in_a_spotify_app_is_no_hang(self):
        self.play()
        self.sound(1000)
        self.state("paused", "a", position_ms=1000)
        self.no_data(20_000)
        self.assertEqual(self.soloist.seeks, [])
        self.assertTrue(self.playback.wants_soloist)

    def test_soloist_stays_wanted_while_it_hangs(self):
        """Or the bridge would pause it as something nobody asked for."""
        self.play()
        self.silence(30_000)
        self.assertEqual(self.soloist.seeks, [0])
        self.assertTrue(self.playback.wants_soloist)

    def test_skip_has_a_rule_of_its_own(self):
        """See test_skipping.py; and silence from before it does not count after it."""
        self.play()
        self.queue(("b", "context"), ("c", "context"))
        self.sound(1000)
        self.silence(4500)
        self.playback.skip(1, None)
        self.silence(20_000)
        self.no_data(20_000)
        self.assertEqual(self.soloist.seeks, [])
        self.event("track_changed", item=item("b"))
        self.state("playing", "b")
        self.out()
        self.silence(4500)
        self.assertEqual(self.soloist.seeks, [])
        self.silence(600)
        self.assertEqual(self.soloist.seeks, [0])

    def test_skip_out_of_a_hang(self):
        self.play()
        self.queue(("b", "context"), ("c", "context"))
        self.sound(1000)
        self.silence(5100)  # and Soloist has not answered yet
        self.playback.skip(1, None)
        self.out()
        self.event("track_changed", item=item("b"))
        self.state("playing", "b")
        self.pipe_stays_empty(0.1)
        self.sound(200)
        self.assertEqual(self.out()[-2:], [Track(1, 0, 10_000), 200])

    def test_silence_before_a_pause_does_not_count_after_it(self):
        self.play()
        self.sound(1000)
        self.silence(4000)
        self.playback.pause()
        self.state("paused", "a", position_ms=5000)
        self.now += 100
        self.playback.resume()
        self.state("playing", "a", position_ms=5000)
        self.silence(4000)
        self.assertEqual(self.soloist.seeks, [])

    def test_time_in_which_the_box_took_nothing_does_not_count(self):
        self.play()
        self.sound(1000)
        self.silence(100)
        self.now += 60  # its Wi-Fi was gone
        self.silence(100)
        self.assertEqual(self.soloist.seeks, [])

    def test_end_that_was_known_already_comes_without_the_rest(self):
        self.play(position_ms=9000)
        self.queue(("x", "autoplay"))
        self.sound(800)
        self.event("track_changed", item=item("x"))
        self.no_data(5400)
        self.assertEqual(self.soloist.seeks, [])
        self.assertEqual(self.playback.phase, Phase.OVER)
        self.assertEqual(self.soloist.commands[-1], "pause")


class SomethingElse(ContextPlaybackTest):
    def test_another_context_or_device_in_the_middle_silences_the_stream(self):
        for how in ({"context": OTHER}, {"active": False}):
            with self.subTest(how):
                self.setUp()
                self.play()
                self.queue(("b", "context"))
                self.sound(1000)
                self.state("playing", "x", **how)
                self.sound(1000)
                self.assertEqual(self.out(), [Track(0, 0, 10_000), 1000])
                self.assertEqual(self.playback.phase, Phase.LOST)
                self.assertEqual((self.lost, self.takeovers), (1, 1))

    def test_takeover_counts_while_the_box_is_paused_too(self):
        for how in ({"context": OTHER}, {"active": False}):
            for position_ms in (1000, 9000):  # also just before the end of the last Track
                with self.subTest(how, position_ms=position_ms):
                    self.setUp()
                    self.play(position_ms=position_ms)
                    self.queue()
                    self.sound(500)
                    self.playback.pause()
                    self.state("paused", "a", position_ms=position_ms + 500)
                    self.state("playing", "x", **how)
                    self.assertEqual(self.takeovers, 1)
                    self.assertFalse(self.playback.wants_soloist)

    def test_track_that_somebody_put_into_the_queue_is_a_takeover(self):
        self.play(position_ms=9000)
        self.queue(("x", "queue"), ("b", "context"))
        self.sound(1100)
        self.event("track_changed", item=item("x"))
        self.sound(300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000])
        self.assertEqual(self.takeovers, 1)

    def test_track_from_the_queue_after_the_last_one_is_the_end(self):
        self.play(position_ms=9000)
        self.queue(("x", "queue"))
        self.sound(900)
        self.event("track_changed", item=item("x"))
        self.sound(300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000])
        self.assertEqual((self.playback.phase, self.lost), (Phase.OVER, 0))

    def test_what_follows_stays_the_end_when_the_box_pauses_then(self):
        self.play(position_ms=9000)
        self.queue()
        self.sound(800)
        self.state("playing", "x", context=OTHER)
        self.playback.pause()
        self.state("playing", "x", context=OTHER, position_ms=100)
        self.assertEqual(self.lost, 0)
        self.sound(300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000])
        self.assertEqual(self.playback.phase, Phase.OVER)

    def test_what_somebody_starts_after_the_last_track_is_not_heard(self):
        self.play(position_ms=9000)
        self.queue()
        self.sound(1000)
        self.state("paused", "a", position_ms=0)
        self.state("playing", "x", context=OTHER)
        self.sound(300)
        self.assertEqual(self.out(), [Track(0, 9000, 10_000), 1000])
        self.assertEqual((self.playback.phase, self.lost), (Phase.OVER, 0))

    def test_paused_soloist_that_loses_its_session_cannot_go_on(self):
        for event in ({"type": "auth_state", "logged_in": False, "is_active": False}, {"type": "disconnected"}):
            with self.subTest(event):
                self.setUp()
                self.play()
                self.playback.pause()
                self.state("paused", "a", position_ms=100)
                self.event(**event)
                self.assertEqual((self.lost, self.takeovers), (1, 0))
                self.playback.resume()
                self.assertEqual(self.soloist.commands[-1], "pause")

    def test_nobody_is_paused_after_that(self):
        self.play()
        self.state("playing", "x", context=OTHER)
        before = list(self.soloist.commands)
        self.playback.pause()
        self.playback.resume()
        self.playback.close()
        self.assertEqual(self.soloist.commands, before)

    def test_events_that_are_not_as_documented_do_no_harm(self):
        self.play()
        for event in ({"item": None}, {"item": {"uri": 5}}, {"status": 7, "context": "x"}, {"position": []}):
            self.event("playback_state", **event)
        self.event("queue_changed", upcoming=[None, {"item": 3}])
        self.sound(100)
        self.assertEqual(self.out(), [Track(0, 0, 10_000), 100])


if __name__ == "__main__":
    unittest.main()
