"""Updating Soloist as a whole, with a simulated download and a stand-in that really runs."""

import socket
import subprocess
import tarfile
import tempfile
import time
import unittest
from datetime import datetime
from pathlib import Path

from sanja_bridge import soloist_api
from sanja_bridge.soloist_builds import BuildError, Builds
from sanja_bridge.soloist_update import Outcome, Patience, Updater

STAND_IN = (Path(__file__).parents[1] / "install_test" / "stand_in_soloist.py").read_text()
DAY_S = 86400
NIGHT = datetime(2027, 1, 10, 3, 30)
IMPATIENT = Patience(start_s=3, stay_s=0.3, look_every_s=0.05)


def version(number: int, days_old: float = 1) -> str:
    built = int(time.time() - days_old * DAY_S)
    return STAND_IN.replace("stand-in 1", f"stand-in {number}").replace("BUILT = 0", f"BUILT = {built}")


class SimulatedDaemon:
    """What systemd does with Soloist: runs the build in use."""

    def __init__(self, root: Path, data: Path):
        self._root, self._data = root, data
        with socket.create_server(("127.0.0.1", 0)) as free:
            self.port = free.getsockname()[1]
        self._process: subprocess.Popen | None = None
        self.starts = 0

    def start(self) -> None:
        self.starts += 1
        self._process = subprocess.Popen(
            [self._root / "current" / "soloist", "--device-name", "Sanja Box", "--ws", f"127.0.0.1:{self.port}",
             "--data-dir", self._data, "--cache-dir", self._root.parent],
            stderr=subprocess.DEVNULL,
        )  # fmt: skip

    def stop(self) -> None:
        if self._process:
            self._process.kill()
            self._process.wait()

    def pid(self) -> int:
        return self._process.pid if self._process and self._process.poll() is None else 0

    def has_expired(self) -> bool:
        return self._process is not None and self._process.poll() == 10

    def logged_in(self) -> bool | None:
        return soloist_api.logged_in(self.port, 1)


class UpdateTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.home = Path(temporary.name)
        self.root = self.home / "soloist"
        self.data = self.home / "state" / "soloist"
        self.data.mkdir(parents=True)
        (self.data / "api-key").write_text("the key")
        (self.data / "session").write_text("the login")
        self.daemon = SimulatedDaemon(self.root, self.data)
        self.addCleanup(self.daemon.stop)
        self.now = NIGHT
        self.playing: list[bool | None] = [False]  # the answers, the last one for good
        self.offered: str | None = None  # what Spotify has; None: unreachable
        self.downloads = 0
        self.archives: dict[str, Path] = {}

    def pack(self, program: str) -> Path:
        script = self.home / "program"
        script.write_text(program)
        script.chmod(0o755)
        # The same program is the same archive, as on Spotify's server.
        archive = self.archives.setdefault(program, self.home / f"archive-{len(self.archives)}.tar.gz")
        if archive.exists():
            return archive
        with tarfile.open(archive, "w:gz") as tar:
            tar.add(script, "soloist")
        return archive

    def install(self, program: str) -> None:
        builds = Builds(self.root)
        builds.use(builds.add(self.pack(program)))
        self.daemon.start()
        self.wait_until_it_answers()

    def wait_until_it_answers(self) -> None:
        deadline = time.monotonic() + 5
        while self.daemon.logged_in() is None and self.daemon.pid():
            self.assertLess(time.monotonic(), deadline)
            time.sleep(0.02)

    def download(self, path: Path) -> None:
        self.downloads += 1
        if self.offered is None:
            raise BuildError("cannot download Soloist: unreachable")
        path.write_bytes(self.pack(self.offered).read_bytes())

    def updater(self) -> Updater:
        def ask():
            return self.playing.pop(0) if len(self.playing) > 1 else self.playing[0]

        def sleep(seconds: float) -> None:
            if seconds >= 1:  # waiting for quiet
                self.now = datetime.fromtimestamp(self.now.timestamp() + seconds)
            else:
                time.sleep(seconds)

        return Updater(self.root, self.data, self.daemon, self.download, ask, now=lambda: self.now,
                       sleep=sleep, patience=IMPATIENT)  # fmt: skip

    def update(self, scheduled: bool = False) -> Outcome:
        return self.updater().update(scheduled)

    def in_use(self) -> str:
        return (self.root / "current" / "VERSION").read_text().split(" build")[0]

    def assertRunsWithLogin(self, expected: str):
        self.assertEqual(self.in_use(), expected)
        self.assertTrue(self.daemon.pid())
        self.assertIs(self.daemon.logged_in(), True)
        self.assertEqual((self.data / "api-key").read_text(), "the key")
        self.assertEqual((self.data / "session").read_text(), "the login")
        self.assertEqual([path.name for path in self.data.parent.iterdir()], ["soloist"])
        self.assertFalse((self.root / "trial").exists())


class Updating(UpdateTest):
    def test_new_build_takes_over_with_key_and_login(self):
        self.install(version(1))
        self.offered = version(2)
        self.assertEqual(self.update(), Outcome.UPDATED)
        self.assertRunsWithLogin("stand-in 2")

    def test_nothing_restarts_if_there_is_no_newer_build(self):
        self.offered = version(1)
        self.install(self.offered)
        self.assertEqual(self.update(), Outcome.NEWEST)
        self.assertRunsWithLogin("stand-in 1")
        self.assertEqual(self.daemon.starts, 1)

    def test_old_build_stays_untouched_if_the_new_one_cannot_be_had(self):
        self.install(version(1))
        for offered, outcome in {
            None: Outcome.UNREACHABLE,
            "nonsense": Outcome.UNUSABLE,
            "#!/bin/sh\nexit 1\n": Outcome.UNUSABLE,
            "#!/bin/sh\nexit 10\n": Outcome.UNUSABLE,
        }.items():
            with self.subTest(offered):
                self.offered = offered
                self.assertEqual(self.update(), outcome)
                self.assertRunsWithLogin("stand-in 1")
                self.assertEqual(self.daemon.starts, 1)

    def test_old_build_returns_if_the_new_one_does_not_run_as_a_daemon(self):
        self.install(version(1))
        serves = "    while True:\n        connection, _ = api.accept()"
        logged_in = '(data / "session").exists()'
        broken = {
            "ends at once": version(2).replace(serves, f"    return 1\n{serves}"),
            "has expired": version(2).replace(serves, f"    return 10\n{serves}"),
            "ends soon": version(2).replace(serves, serves.replace("while True", "for _ in range(1)")),
            "does not answer": version(2).replace(serves, f"    signal.pause()\n{serves}"),
            "loses the login": version(2).replace(serves, f'    (data / "session").unlink()\n{serves}'),
            "cannot log in": version(2).replace(f"tell_login(connection, {logged_in})", "tell_login(connection, False)"),
        }
        for case, program in broken.items():
            with self.subTest(case):
                self.assertNotEqual(program, version(2))
                self.offered = program
                self.assertEqual(self.update(), Outcome.WENT_BACK)
                self.assertRunsWithLogin("stand-in 1")
        self.offered = version(3)
        self.assertEqual(self.update(), Outcome.UPDATED)
        self.assertRunsWithLogin("stand-in 3")

    def test_login_has_to_survive_also_if_soloist_was_just_restarted(self):
        """As by the installer: it answers after a moment, and is logged in after another."""
        (self.data / "spotify-connected").touch()
        self.install(version(1))
        answers = iter([None, None, False, False])
        original = self.daemon.logged_in
        self.daemon.logged_in = lambda: next(answers, True) if self.daemon.starts == 1 else original()
        self.offered = version(2).replace('(data / "session").exists())', "False)")
        self.assertEqual(self.update(), Outcome.WENT_BACK)
        self.assertRunsWithLogin("stand-in 1")

    def test_bridge_that_was_never_connected_to_spotify_is_updated_too(self):
        (self.data / "session").unlink()
        self.install(version(1))
        self.offered = version(2)
        self.assertEqual(self.update(), Outcome.UPDATED)
        self.assertEqual(self.in_use(), "stand-in 2")

    def test_says_so_if_an_expired_build_was_replaced_and_the_login_is_gone(self):
        (self.data / "session").unlink()
        (self.data / "spotify-connected").touch()  # it was connected once
        self.install(version(1).replace('if (data / "test-expired").exists():', "if True:"))
        self.assertTrue(self.daemon.has_expired())
        self.offered = version(2)
        self.assertEqual(self.update(), Outcome.UPDATED_WITHOUT_LOGIN)
        self.assertEqual(self.in_use(), "stand-in 2")

    def test_update_that_was_cut_off_is_undone(self):
        self.install(version(1))
        self.offered = version(2)

        class PowerCut(BaseException):
            pass

        moments = {
            "before the new one starts": "start",
            "while the new one is watched": "pid",
            "before the old one stops": "stop",
        }
        for case, moment in moments.items():
            with self.subTest(case):
                original = getattr(self.daemon, moment)

                def cut():
                    raise PowerCut

                setattr(self.daemon, moment, cut)
                with self.assertRaises(PowerCut):
                    self.update()
                setattr(self.daemon, moment, original)
                self.daemon.stop()
                (self.data / "session").write_text("changed by the new one")
                if moment == "stop":  # nothing was kept yet, nor changed
                    (self.data / "session").write_text("the login")
                self.updater().recover(restart=False)
                self.daemon.start()
                self.wait_until_it_answers()
                self.assertRunsWithLogin("stand-in 1")

    def test_nothing_to_undo_changes_nothing(self):
        self.install(version(1))
        self.updater().recover(restart=True)
        self.assertEqual(self.daemon.starts, 1)
        self.assertRunsWithLogin("stand-in 1")


class WhenToUpdate(UpdateTest):
    def setUp(self):
        super().setUp()
        self.install(version(1))
        self.offered = version(2)

    def test_not_by_day_even_if_the_timer_says_so(self):
        for hour in (0, 6, 12, 23):  # the clock of a Raspberry Pi jumps after a power cut
            self.now = NIGHT.replace(hour=hour)
            self.assertEqual(self.update(scheduled=True), Outcome.NOT_NIGHT)
        self.assertEqual(self.downloads, 0)
        self.assertRunsWithLogin("stand-in 1")

    def test_by_hand_at_any_time(self):
        self.now = NIGHT.replace(hour=15)
        self.assertEqual(self.update(), Outcome.UPDATED)

    def test_waits_at_night_until_nothing_plays(self):
        self.playing = [True] * 30 + [None, False]
        self.assertEqual(self.update(scheduled=True), Outcome.UPDATED)

    def test_gives_up_in_the_morning_if_something_plays_all_night(self):
        self.playing = [True]
        self.assertEqual(self.update(scheduled=True), Outcome.PLAYING)
        self.assertEqual(self.now.hour, 6)
        self.assertEqual(self.downloads, 0)
        self.assertRunsWithLogin("stand-in 1")

    def test_by_hand_it_does_not_wait(self):
        for playing, outcome in {True: Outcome.PLAYING, None: Outcome.CANNOT_TELL}.items():
            self.playing = [playing]
            self.assertEqual(self.update(), outcome)
            self.assertEqual(self.now, NIGHT)
            self.assertRunsWithLogin("stand-in 1")

    def test_something_that_starts_during_the_download_is_not_interrupted(self):
        self.playing = [False, True]
        self.assertEqual(self.update(), Outcome.PLAYING)
        self.assertEqual(self.downloads, 1)
        self.assertEqual(self.daemon.starts, 1)
        self.assertRunsWithLogin("stand-in 1")


class Expired(UpdateTest):
    def test_updates_although_nobody_can_tell_whether_something_plays(self):
        for case, program in {
            "says Soloist": version(1).replace('if (data / "test-expired").exists():', "if True:"),
            "says its build date": version(1, days_old=91),
        }.items():
            with self.subTest(case):
                self.install(program)
                self.offered = version(2)
                self.playing = [None]
                self.assertEqual(self.update(), Outcome.UPDATED)
                self.assertRunsWithLogin("stand-in 2")
                self.daemon.stop()

    def test_what_plays_is_not_interrupted_all_the_same(self):
        self.install(version(1, days_old=91))
        self.offered = version(2)
        self.playing = [True]
        self.assertEqual(self.update(), Outcome.PLAYING)
