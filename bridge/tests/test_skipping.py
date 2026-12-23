"""The bridge's decisions for Next and Prev, for what the simulated Soloist does not do: other orders of events,
reports that come late or not at all."""

import unittest

from sanja_bridge.context_playback import Phase
from sanja_bridge.skipping import NEXT, PREVIOUS, RESTART, Place
from sanja_bridge.sound import Track

from .test_context_playback import OTHER, ContextPlaybackTest, item

LAST = [("x", "autoplay"), ("y", "autoplay")]


class SkippingTest(ContextPlaybackTest):
    def at(self, track: str, index: int, *upcoming: tuple[str, str], position_ms: int = 0) -> None:
        """The box hears this Track of the Context, and Soloist has nothing left to do."""
        self.play(track, index, position_ms)
        self.queue(*upcoming)
        self.sound(1000)
        self.out()
        self.soloist.commands.clear()

    def moves_to(self, track: str, *upcoming: tuple[str, str]) -> None:
        self.event("track_changed", item=item(track))
        self.queue(*upcoming)

    def seeks(self) -> None:
        self.event("command_result", command="seek")

    def loads(self, track: str, position_ms: int = 0) -> None:
        self.state("buffering", track, position_ms=position_ms)
        self.state("playing", track, position_ms=position_ms)

    def commands(self) -> list[str]:
        """Those since the last call that change something."""
        commands = [name for name in self.soloist.commands if not name.startswith("get_")]
        self.soloist.commands.clear()
        return commands


class Next(SkippingTest):
    def test_box_learns_the_track_at_once_and_hears_only_its_sound(self):
        self.at("a", 0, ("b", "context"), ("c", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.assertEqual(self.commands(), ["skip_next"])
        self.assertEqual(self.out(), [Track(1, 0, 0)])
        self.sound(200)  # still the old Track
        self.moves_to("b", ("c", "context"))
        self.pipe_stays_empty(0.1)
        self.loads("b")
        self.sound(300)
        self.assertEqual(self.out(), [Track(1, 0, 10_000), 300])
        self.assertEqual(self.commands(), [])

    def test_what_was_in_the_pipe_is_not_heard_if_soloist_never_seems_to_load(self):
        self.at("a", 0, ("b", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.out()
        self.moves_to("b", *LAST)
        self.state("playing", "b")
        self.playback.captured(b"\1\0\1\0" * 2048)
        self.sound(100)
        self.assertEqual(self.out(), [Track(1, 0, 10_000), 100])

    def test_old_sound_that_comes_after_the_pipe_was_empty_is_not_heard(self):
        """PulseAudio had rendered it, or had not heard of the skip yet; Soloist already loads."""
        for blocks in (1, 5):
            with self.subTest(blocks=blocks):
                self.setUp()
                self.at("a", 0, ("b", "context"), ("c", "context"))
                self.playback.skip(NEXT, Place(0, 700))
                self.moves_to("b", ("c", "context"))
                self.out()
                self.state("buffering", "b")
                for _ in range(blocks):
                    self.playback.pipe_is_empty()
                    self.now += 0.01
                    self.playback.captured(b"\7\0\1\0" * 1024)
                self.pipe_stays_empty(0.1)
                self.sound(30)  # it may come before the report
                self.state("playing", "b")
                self.sound(300)
                self.assertEqual(self.out(), [Track(1, 0, 10_000), 330])

    def test_without_a_gap_old_sound_is_told_apart_by_how_much_there_can_be(self):
        """Rather a bit of the new Track is lost than the old one heard."""
        self.at("a", 0, ("b", "context"), ("c", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.moves_to("b", ("c", "context"))
        self.out()
        self.state("buffering", "b")
        self.playback.captured(b"\7\0\1\0" * 5000)
        self.state("playing", "b")
        self.playback.captured(b"\7\0\1\0" * 2048)  # the pipe, and what PulseAudio had rendered
        self.sound(300)
        self.assertEqual(self.out(), [Track(1, 0, 10_000), 300])

    def test_soloist_that_is_on_the_next_track_already_starts_it_over(self):
        self.at("a", 0, ("b", "context"), ("c", "context"), position_ms=8900)
        self.moves_to("b", ("c", "context"))  # the box hears the end of a
        self.playback.skip(NEXT, Place(0, 9500))
        self.assertEqual(self.commands(), ["seek"])
        self.seeks()
        self.state("playing", "b")
        self.assertEqual(self.out(), [Track(1, 0, 10_000), Track(1, 0, 10_000)])

    def test_track_that_is_about_to_end_by_itself_is_kept_from_it(self):
        """Its end and the skip would be two Tracks."""
        self.at("a", 0, ("b", "context"), ("c", "context"), position_ms=8000)
        self.playback.skip(NEXT, Place(0, 8500))
        self.assertEqual(self.commands(), ["seek"])
        self.seeks()
        self.assertEqual(self.commands(), ["skip_next"])

    def test_it_goes_back_if_the_track_ended_by_itself_too(self):
        self.at("a", 0, ("b", "context"), ("c", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.moves_to("b", ("c", "context"))
        self.moves_to("c", *LAST)
        self.assertEqual(self.commands(), ["skip_next", "skip_prev"])
        self.moves_to("b", ("c", "context"))
        self.loads("b")
        self.assertEqual(self.out(), [Track(1, 0, 0), Track(1, 0, 10_000)])


    def test_track_that_somebody_has_put_into_the_queue_is_passed_over(self):
        self.at("a", 0, ("q", "queue"), ("b", "context"), ("c", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.moves_to("q", ("b", "context"), ("c", "context"))
        self.moves_to("b", ("c", "context"))
        self.loads("b")
        self.assertEqual(self.commands(), ["skip_next", "skip_next"])
        self.assertEqual(self.out(), [Track(1, 0, 0), Track(1, 0, 10_000)])

    def test_soloist_may_play_all_the_time(self):
        self.at("a", 0, ("b", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.assertTrue(self.playback.wants_soloist)
        self.moves_to("b", *LAST)
        self.assertTrue(self.playback.wants_soloist)
        self.loads("b")
        self.assertTrue(self.playback.wants_soloist)


class SeveralPresses(SkippingTest):
    def test_they_add_up_one_report_at_a_time(self):
        self.at("a", 0, ("b", "context"), ("c", "context"), ("d", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.playback.skip(NEXT, None)
        self.assertEqual(self.commands(), ["skip_next"])
        self.moves_to("b", ("c", "context"), ("d", "context"))
        self.assertEqual(self.commands(), ["skip_next"])
        self.event("track_changed", item=item("b"))  # late, about the first
        self.state("playing", "b")
        self.sound(300)
        self.assertEqual(self.out(), [Track(2, 0, 0)])
        self.moves_to("c", ("d", "context"))
        self.loads("c")
        self.assertEqual(self.out(), [Track(2, 0, 10_000)])
        self.assertEqual(self.commands(), [])

    def test_next_and_prev_cancel_each_other_out(self):
        self.at("b", 1, ("c", "context"), *LAST)
        self.playback.skip(NEXT, Place(1, 700))
        self.playback.skip(PREVIOUS, None)
        self.assertEqual(self.out(), [Track(1, 0, 10_000)])
        self.moves_to("c", *LAST)
        self.assertEqual(self.commands(), ["skip_next", "skip_prev"])
        self.moves_to("b", ("c", "context"), *LAST)
        self.loads("b")
        self.assertEqual(self.out(), [Track(1, 0, 10_000)])

    def test_presses_beyond_the_last_track_do_not_count(self):
        self.at("b", 1, ("c", "context"), *LAST)
        for heard in (Place(1, 700), None, None):
            self.playback.skip(NEXT, heard)
        self.assertEqual(self.out(), [Track(2, 0, 0)])
        self.playback.skip(PREVIOUS, None)
        self.assertEqual(self.out(), [Track(1, 0, 10_000)])

    def test_more_presses_than_soloist_lists_tracks(self):
        self.at("0", 0, *[(str(n), "context") for n in range(1, 11)])
        self.playback.skip(NEXT, Place(0, 700))
        for _ in range(10):
            self.playback.skip(NEXT, None)
        self.assertEqual(self.out(), [])  # nobody knows yet whether there is an 11th
        for n in range(1, 11):
            self.moves_to(str(n), *[(str(m), "context") for m in range(n + 1, 12)][:10], *LAST)
        self.assertEqual(self.out(), [Track(11, 0, 0)])

    def test_press_before_the_context_has_begun(self):
        self.ask(index=1)
        self.playback.skip(NEXT, None)
        self.assertEqual(self.commands(), [])
        self.loads("b")
        self.assertEqual(self.out(), [])
        self.queue(("c", "context"), *LAST)
        self.assertEqual(self.out(), [Track(2, 0, 0)])
        self.assertEqual(self.commands(), ["skip_next"])


class Prev(SkippingTest):
    def test_restart_seeks(self):
        self.at("b", 1, ("c", "context"))
        self.playback.skip(RESTART, Place(1, 5000))
        self.assertEqual(self.commands(), ["seek"])
        self.sound(100)
        self.seeks()
        self.state("playing", "b")
        self.pipe_stays_empty(0.1)
        self.sound(100)
        self.assertEqual(self.out(), [Track(1, 0, 10_000), Track(1, 0, 10_000), 100])

    def test_previous_goes_to_the_start_first_as_soloist_would_only_restart(self):
        self.at("b", 1, ("c", "context"))
        self.playback.skip(PREVIOUS, Place(1, 2900))
        self.assertEqual(self.commands(), ["seek"])
        self.seeks()
        self.assertEqual(self.commands(), ["skip_prev"])
        self.moves_to("a", ("b", "context"))
        self.loads("a")
        self.assertEqual(self.out(), [Track(0, 0, 0), Track(0, 0, 10_000)])

    def test_restart_while_soloist_is_on_the_next_track_goes_back(self):
        self.at("a", 0, ("b", "context"), position_ms=8900)
        self.moves_to("b", *LAST)
        self.playback.skip(RESTART, Place(0, 9500))
        self.seeks()
        self.assertEqual(self.commands(), ["seek", "skip_prev"])
        self.moves_to("a", ("b", "context"))
        self.loads("a")
        self.assertEqual(self.out()[-1], Track(0, 0, 10_000))

    def test_soloist_that_is_paused_is_told_to_play(self):
        self.at("b", 1, ("c", "context"))
        self.playback.pause()
        self.state("paused", "b", position_ms=1000)
        self.playback.skip(RESTART, Place(1, 5000))
        self.seeks()
        self.assertEqual(self.commands(), ["pause", "seek", "play"])

    def test_card_taken_off_during_a_skip_pauses_soloist_where_it_goes(self):
        self.at("b", 1, ("c", "context"))
        self.playback.skip(NEXT, Place(1, 700))
        self.playback.pause()
        self.moves_to("c", *LAST)
        self.loads("c")
        self.assertEqual(self.commands(), ["skip_next", "pause"])

    def test_context_that_is_stopped_during_a_skip_is_paused(self):
        self.at("b", 1, ("c", "context"))
        self.playback.skip(NEXT, Place(1, 700))
        self.playback.close()
        self.assertEqual(self.commands(), ["skip_next", "pause"])


class LastTrack(SkippingTest):
    def test_next_goes_on_where_it_was_heard(self):
        self.at("c", 2, *LAST)
        self.playback.skip(NEXT, Place(2, 700))
        self.assertEqual(self.commands(), ["seek"])
        self.assertEqual(self.out(), [Track(2, 700, 10_000)])
        self.seeks()
        self.state("playing", "c", position_ms=720)
        self.assertEqual(self.out(), [Track(2, 720, 10_000)])

    def test_next_waits_until_soloist_says_whether_there_is_one(self):
        self.play("b", 1)
        self.commands()
        self.sound(1000)
        self.out()
        self.playback.skip(NEXT, Place(1, 700))
        self.assertEqual(self.commands(), [])
        self.queue(("c", "context"))
        self.assertEqual(self.commands(), ["skip_next"])

    def test_next_is_not_carried_out_if_soloist_never_says_it(self):
        self.play("b", 1)
        self.commands()
        self.playback.skip(NEXT, Place(1, 700))
        self.playback.skip_is_overdue()
        self.assertEqual(self.commands(), ["seek"])
        self.assertEqual(self.out(), [Track(1, 700, 10_000)])

    def test_queue_of_the_track_before_does_not_count(self):
        self.at("b", 1, ("c", "context"), *LAST)
        self.event("track_changed", item=item("c"))
        self.playback.skip(NEXT, Place(2, 100))
        self.assertEqual(self.commands(), [])
        self.queue(*LAST)
        self.assertEqual(self.commands(), ["seek"])

    def test_prev_while_soloist_has_gone_on_to_autoplay(self):
        """The box still hears the end of the last Track."""
        self.at("c", 2, *LAST, position_ms=8900)
        self.event("track_changed", item=item("x"))
        self.queue(("y", "autoplay"))
        self.sound(300)
        self.assertEqual(self.playback.phase, Phase.OVER)
        self.commands()
        self.playback.skip(PREVIOUS, Place(2, 2000))
        self.seeks()
        self.assertEqual(self.commands(), ["seek", "skip_prev"])
        self.moves_to("c", *LAST)
        self.assertEqual(self.commands(), ["skip_prev"])
        self.moves_to("b", ("c", "context"))
        self.assertEqual(self.out(), [Track(1, 0, 0)])

    def test_autoplay_that_begins_all_the_same_is_left_again(self):
        self.at("b", 1, ("c", "context"))
        self.playback.skip(NEXT, Place(1, 700))
        self.queue(("c", "autoplay"))
        self.event("track_changed", item=item("c"))
        self.assertEqual(self.commands(), ["skip_next", "skip_prev"])
        self.sound(300)
        self.assertEqual(self.out()[-1], Track(1, 700, 0))


class Autoplay(SkippingTest):
    """The box still hears the end of the last Track when Soloist has gone on."""

    def goes_on(self, how: str) -> None:
        """After the last Track, c."""
        if how == "queue first":
            self.queue(("y", "autoplay"), previous="c")
            self.event("track_changed", item=item("x"))
            self.state("playing", "x")
        elif how == "another Context":
            self.state("playing", "x", context=OTHER)
        elif how == "another Context, unannounced":
            self.queue(previous="b")
            self.state("playing", "z", context=OTHER)
        elif how == "Track first, then the Context":
            self.queue(previous="b")
            self.event("track_changed", item=item("z"))
            self.state("playing", "z", context=OTHER)
        elif how == "Context first, then the Track":
            self.event("context_changed", context={"uri": OTHER})
            self.state("playing", "x", context=OTHER)
        elif how == "from the queue":
            self.queue(("q", "queue"), previous="b")
            self.event("track_changed", item=item("q"))
            self.state("playing", "q")

    WAYS = ("queue first", "another Context", "another Context, unannounced", "Track first, then the Context",
            "Context first, then the Track", "from the queue")  # fmt: skip

    def comes_back(self) -> None:
        """What Soloist does for skip_prev at the start of a Track after the last one."""
        self.event("track_changed", item=item("c"))
        self.queue(*LAST, previous="ba")
        self.state("buffering", "c")

    def test_next_after_it_has_begun_stays_on_the_last_track(self):
        for how in self.WAYS:
            for end_heard in (False, True):
                with self.subTest(how, end_heard=end_heard):
                    self.setUp()
                    self.at("c", 2, *LAST, position_ms=8700)
                    self.goes_on(how)
                    self.sound(400 if end_heard else 0)
                    self.out()
                    self.commands()
                    self.playback.skip(NEXT, Place(2, 9500))
                    self.assertEqual([(track.index, track.offset_ms) for track in self.out()], [(2, 9500)])
                    self.sound(300)
                    self.seeks()
                    self.comes_back()
                    self.seeks()
                    self.assertEqual(self.commands()[:4], ["seek", "skip_prev", "seek"])
                    self.assertEqual(self.soloist.seeks, [0, 9500])
                    self.state("playing", "c", position_ms=9500)
                    self.assertEqual(self.out(), [Track(2, 9500, 10_000)])
                    self.assertEqual(self.lost, 0)

    def test_prev_after_it_has_begun_goes_to_the_track_before(self):
        for how in self.WAYS:
            with self.subTest(how):
                self.setUp()
                self.at("c", 2, *LAST, position_ms=8900)
                self.goes_on(how)
                self.sound(300)
                self.commands()
                self.playback.skip(PREVIOUS, Place(2, 2000))
                self.seeks()
                self.comes_back()
                self.assertEqual(self.commands(), ["seek", "skip_prev", "skip_prev"])
                self.moves_to("b", ("c", "context"))
                self.loads("b")
                self.assertEqual(self.out()[-1], Track(1, 0, 10_000))
                self.assertEqual(self.lost, 0)

    def test_it_may_begin_during_the_skip(self):
        for how in self.WAYS:
            for step, goal in ((NEXT, Place(2, 9500)), (RESTART, Place(2)), (PREVIOUS, Place(1))):
                with self.subTest(how, step=step):
                    self.setUp()
                    self.at("c", 2, *LAST, position_ms=8700)
                    self.playback.skip(step, Place(2, 9500))
                    self.goes_on(how)
                    self.seeks()  # carried out in what follows, too late
                    if step == NEXT:
                        self.seeks()  # to its beginning
                    self.comes_back()
                    if step == NEXT:
                        self.seeks()
                    elif step == PREVIOUS:
                        self.moves_to("b", ("c", "context"))
                    self.loads("cb"[step == PREVIOUS], position_ms=goal.offset_ms)
                    places = [(track.index, track.offset_ms) for track in self.out()]
                    self.assertEqual(set(places), {(goal.index, goal.offset_ms)})
                    self.assertEqual((self.lost, self.playback.phase), (0, Phase.PLAYING))

    def test_soloist_that_cannot_go_back_is_a_plain_interruption_where_the_skip_went(self):
        for how in self.WAYS:
            for step, goal in ((NEXT, Place(2, 9500)), (PREVIOUS, Place(1))):
                with self.subTest(how, step=step):
                    self.setUp()
                    self.at("c", 2, *LAST, position_ms=8700)
                    self.goes_on(how)
                    self.playback.skip(step, Place(2, 9500))
                    for _ in range(2):
                        self.seeks()  # but skip_prev shows no effect
                        self.playback.skip_is_overdue()
                    places = [(track.index, track.offset_ms) for track in self.out()]
                    self.assertEqual(places, [(goal.index, goal.offset_ms)])
                    self.assertEqual((self.lost, self.takeovers), (1, 0))

    def test_same_track_in_another_context_is_not_the_way_back(self):
        self.at("c", 2, *LAST, position_ms=8700)
        self.goes_on("another Context")
        self.playback.skip(NEXT, Place(2, 9500))
        self.seeks()
        self.state("playing", "c", context=OTHER)
        self.sound(300)
        self.playback.skip_is_overdue()
        self.playback.skip_is_overdue()
        self.assertEqual(self.out(), [Track(2, 9500, 0)])
        self.assertEqual((self.lost, self.takeovers), (1, 0))

    def test_another_device_is_a_takeover_all_the_same(self):
        self.at("c", 2, *LAST, position_ms=8700)
        self.playback.skip(PREVIOUS, Place(2, 2000))
        self.goes_on("another Context")
        self.state("playing", "x", context=OTHER, active=False)
        self.out()
        self.assertEqual(self.takeovers, 1)


class NotCarriedOut(SkippingTest):
    def test_skip_without_any_report_is_tried_again_and_then_given_up(self):
        self.at("a", 0, ("b", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.playback.skip_is_overdue()
        self.assertEqual(self.commands(), ["skip_next", "skip_next"])
        self.playback.skip_is_overdue()
        self.assertEqual(self.playback.phase, Phase.LOST)
        self.assertEqual(self.lost, 0)
        self.assertEqual(self.out(), [Track(1, 0, 0)])  # the box knows the Track first
        self.assertEqual(self.lost, 1)

    def test_prev_without_any_effect_is_given_up_too(self):
        self.at("b", 1, ("c", "context"))
        self.playback.skip(PREVIOUS, Place(1, 700))
        self.seeks()
        self.playback.skip_is_overdue()
        self.seeks()  # done again before the second attempt, which is no progress
        self.assertEqual(self.commands(), ["seek", "skip_prev", "seek", "skip_prev"])
        self.playback.skip_is_overdue()
        self.assertEqual(self.out(), [Track(0, 0, 0)])
        self.assertEqual(self.lost, 1)

    def test_skip_that_is_carried_out_twice_in_the_end_is_corrected(self):
        self.at("a", 0, ("b", "context"), ("c", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.playback.skip_is_overdue()
        self.moves_to("b", ("c", "context"))
        self.moves_to("c", *LAST)
        self.assertEqual(self.commands(), ["skip_next", "skip_next", "skip_prev"])
        self.moves_to("b", ("c", "context"))
        self.loads("b")
        self.assertEqual(self.out()[-1], Track(1, 0, 10_000))

    def test_track_that_does_not_begin_is_told_to_play(self):
        self.at("a", 0, ("b", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.moves_to("b", *LAST)
        self.state("buffering", "b")
        self.playback.skip_is_overdue()
        self.assertEqual(self.commands(), ["skip_next", "play"])
        self.state("playing", "b")
        self.assertEqual(self.playback.phase, Phase.PLAYING)

    def test_another_context_during_a_skip_is_a_takeover(self):
        self.at("a", 0, ("b", "context"))
        self.playback.skip(NEXT, Place(0, 700))
        self.state("playing", "z", context=OTHER)
        self.assertEqual(self.out(), [Track(1, 0, 0)])
        self.assertEqual(self.takeovers, 1)

    def test_press_that_crosses_the_news_of_the_loss_is_answered_with_it(self):
        self.at("a", 0, ("b", "context"))
        self.event("disconnected")
        self.assertEqual(self.lost, 1)
        self.playback.skip(NEXT, Place(0, 700))
        self.out()
        self.assertEqual(self.lost, 2)
        self.assertEqual(self.commands(), [])


if __name__ == "__main__":
    unittest.main()
