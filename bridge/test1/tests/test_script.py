"""The whole script on a terminal, with real PulseAudio, against the stand-in."""

import json
import os
import pty
import re
import select
import signal
import stat
import subprocess
import tempfile
import threading
import time
import unittest
from pathlib import Path

from simulated_soloist.library import ALBUM, PLAYLIST, SHOW
from simulated_soloist.web_api import SimulatedWebApi
from soloist_test.system import unsupported

from .test_parts import visit

SCRIPT = Path(__file__).parents[1] / "test1.sh"
UNITS = Path("/tmp/units")
AVAHI = UNITS / "avahi-daemon.service"
API_KEY = "short-key-0815"  # too short to look like one
CLIENT_ID = "0123456789abcdef0123456789abcdef"


class Terminal:
    """A Parent who reads the prompts and answers them."""

    def __init__(self, arguments: list[str], environment: dict[str, str]):
        self.shown = ""
        self._read = 0
        self.pid, self._fd = pty.fork()
        if self.pid == 0:
            os.execve(SCRIPT, [str(SCRIPT), *arguments], environment)

    def expect(self, *patterns: str, timeout: float = 60) -> re.Match:
        """Waits for one of the texts and goes on reading after it."""
        deadline = time.monotonic() + timeout
        while True:
            for pattern in patterns:
                if match := re.compile(pattern).search(self.shown, self._read):
                    self._read = match.end()
                    return match
            if time.monotonic() > deadline or not self._more():
                raise AssertionError(f"{patterns} not shown, but:\n{self.shown[-3000:]}")

    def _more(self) -> bool:
        if select.select([self._fd], [], [], 0.2)[0]:
            try:
                data = os.read(self._fd, 65536)
            except OSError:
                return False
            self.shown += data.decode(errors="replace").replace("\r\n", "\n")
            return bool(data)
        return True

    def type(self, text: str) -> None:
        os.write(self._fd, text.encode() + b"\n")

    def answer(self, prompt: str, text: str, timeout: float = 60) -> re.Match:
        match = self.expect(prompt, timeout=timeout)
        self.type(text)
        return match

    def finish(self, timeout: float = 60) -> int:
        deadline = time.monotonic() + timeout
        while self._more():
            if time.monotonic() > deadline:
                raise AssertionError(f"still running:\n{self.shown[-3000:]}")
        return os.waitstatus_to_exitcode(os.waitpid(self.pid, 0)[1])


class ScriptTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.home = Path(directory.name)
        self.state = self.home / ".local/state/sanja-box-test1"
        self.spotify = SimulatedWebApi(self.state / "soloist-data")
        self.addCleanup(self.spotify.close)
        UNITS.mkdir(exist_ok=True)
        AVAHI.unlink(missing_ok=True)  # root may have made it
        AVAHI.touch()
        self.behave()

    def behave(self, **behaviour) -> None:
        (self.home / "behaviour.json").write_text(json.dumps(behaviour))

    def run_script(self, *arguments: str) -> Terminal:
        terminal = Terminal(list(arguments), {
            "PATH": os.environ["PATH"], "HOME": str(self.home), "LANG": "C.UTF-8", "TERM": "xterm",
            "PYTHONDONTWRITEBYTECODE": "1", "SANJA_TEST1_SPOTIFY": self.spotify.url,
            "SIMULATED_SOLOIST": str(self.home / "behaviour.json"),
        })  # fmt: skip
        self.addCleanup(self.kill, terminal.pid)
        return terminal

    def kill(self, pid: int) -> None:
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass

    def install(self, terminal: Terminal) -> None:
        terminal.expect(re.escape("https://developer.spotify.com/terms"))
        self.assertFalse((self.state / "bin/soloist").exists())
        terminal.answer(r"tippe „ja“.*> ", "ja")
        terminal.answer(r"API-Key.*> ", API_KEY)

    def pair(self, terminal: Terminal) -> None:
        self.install(terminal)
        terminal.answer(r"Kopplung zu starten.*> ", "")

    def authorise(self, terminal: Terminal) -> None:
        terminal.expect(re.escape("http://127.0.0.1:8888/callback"))
        terminal.answer(r"Client ID.*> ", CLIENT_ID)
        address = terminal.expect(r"(http://127\.0\.0\.1:\d+/authorize\?\S+)\s")[1]
        terminal.answer(r"Adresse.*> ", visit(address))
        terminal.answer(r"„Simuliertes Kind“.*> ", "j")

    def contexts(self, terminal: Terminal) -> None:
        for name, uri in (("Playlist", PLAYLIST), ("Album", ALBUM), ("Podcast", SHOW)):
            terminal.answer(rf"Link.*{name}.*> ", uri)

    def written(self) -> str:
        """Everything the script has written, apart from the credentials' own files."""
        texts = []
        for path in self.state.rglob("*"):
            if path.is_file() and path.name != "web-api.json" and "soloist-data" not in path.parts:
                texts.append(path.read_text(errors="replace"))
        return "\n".join(texts)

    def assert_tidy(self) -> None:
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            left = subprocess.run(
                ["pgrep", "-af", "pulseaudio|simulated_soloist --|simulated_soloist -n"], capture_output=True, text=True
            ).stdout
            if AVAHI.exists() and not left:
                return
            time.sleep(0.1)
        self.assertTrue(AVAHI.exists(), "avahi is not running again")
        self.assertEqual(left, "")


class AllTests(ScriptTest):
    def test_a_healthy_soloist_passes_with_a_trial_run_marked_as_such(self):
        terminal = self.run_script()
        terminal.answer(r"Auswahl.*> ", "1")
        terminal.answer(r"Minuten.*> ", "1")
        self.pair(terminal)
        self.authorise(terminal)
        self.contexts(terminal)
        for _ in range(3):
            terminal.answer(r"Track-Nummer.*> ", "")
            terminal.answer(r"Stelle.*> ", "0:10")
        processes = subprocess.run(["ps", "-eo", "args"], capture_output=True, text=True).stdout
        self.assertNotIn(API_KEY, processes)
        terminal.answer(r"Autoplay umgestellt.*> ", "n", timeout=400)
        terminal.expect(r"ERGEBNIS: NOCH NICHT VOLLSTÄNDIG", timeout=200)
        for path in (self.state / "web-api.json", self.state / "soloist-data/api-key"):
            self.assertEqual(stat.S_IMODE(path.stat().st_mode), 0o600)
        self.assertEqual(stat.S_IMODE(self.state.stat().st_mode), 0o700)
        terminal.answer(r"Zugangsdaten.*löschen.*> ", "j")
        terminal.answer(r"entfernen.*> ", "n")
        self.assertEqual(terminal.finish(), 0)

        report = (self.state / "bericht.txt").read_text()
        for title in ("Kopplung", "Playlist, Album", "Übergang", "20-mal weiter", "Meldungen"):
            self.assertRegex(report, rf"{title}[^\n]*: bestanden", report)
        self.assertRegex(report, r"Eine Stunde Ton: nur Probelauf")
        self.assertNotIn("Ton nach 0,0 s", report)
        self.assertIn("GENERALPROBE", report)
        self.assertFalse((self.state / "web-api.json").exists())
        self.assertFalse((self.state / "soloist-data").exists())

        everything = self.written() + terminal.shown.replace("callback?", "")
        for secret in (API_KEY, *self.spotify.issued):
            self.assertNotIn(secret, self.written())
        self.assertNotIn(API_KEY, everything)
        events = "".join(path.read_text() for path in self.state.glob("ereignisse*.jsonl"))
        for expected in ("track_changed", "context_changed", "autoplay", '"abschnitt": "weiter"', '"abschnitt": "ende"'):
            self.assertIn(expected, events)
        self.assertNotIn("Album 4", events)
        sound = [path for path in self.state.rglob("*") if path.is_file() and path.stat().st_size > 1_000_000]
        self.assertEqual(sound, [])
        self.assert_tidy()


class SingleTests(ScriptTest):
    def test_a_refused_pairing_fails_and_ends_the_tests(self):
        self.behave(pairing="denied")
        terminal = self.run_script("--test", "kopplung", "--test", "weiter")
        self.pair(terminal)
        terminal.expect(r"session_access_denied")
        terminal.answer(r"[Nn]och einmal.*> ", "n")
        terminal.expect(r"Kopplung und Neustart: NICHT bestanden")
        terminal.expect(r"20-mal weiter: nicht durchgeführt")
        terminal.expect(r"ERGEBNIS: NICHT BESTANDEN")
        terminal.answer(r"Zugangsdaten.*> ", "n")
        terminal.answer(r"entfernen.*> ", "n")
        self.assertEqual(terminal.finish(), 1)
        self.assert_tidy()
        self.assertIn("using key <entfernt>", (self.state / "soloist.log").read_text())
        self.assertNotIn(API_KEY, self.written())

    def test_a_login_lost_by_the_restart_fails(self):
        self.behave(keeps_login=False)
        terminal = self.run_script("--test", "kopplung")
        self.pair(terminal)
        terminal.expect(r"Kopplung und Neustart: NICHT bestanden", timeout=120)

    def test_stuck_skips_are_reported_and_a_test_can_be_repeated(self):
        self.behave(stuck_skips=[2, 5])
        terminal = self.run_script("--test", "kopplung", "--test", "weiter")
        self.pair(terminal)
        self.authorise(terminal)
        terminal.answer(r"Link.*Playlist.*> ", PLAYLIST)
        terminal.expect(r"20-mal weiter: NICHT bestanden", timeout=240)
        terminal.expect(r"Hängen geblieben: Nr\. 2, 5")
        terminal.answer(r"Zugangsdaten.*> ", "n")
        terminal.answer(r"entfernen.*> ", "n")
        self.assertEqual(terminal.finish(), 1)

        self.behave()
        again = self.run_script("--test", "weiter")
        again.expect(r"Kopplung und Neustart: bestanden", timeout=240)
        again.expect(r"20-mal weiter: bestanden")
        self.assertNotIn("API-Key einfügen", again.shown)

    def test_gaps_and_stalls_in_the_long_run_are_found(self):
        self.behave(stalls=[[10, 1.0], [25, 8.0]])
        terminal = self.run_script("--test", "kopplung", "--test", "dauer", "--minuten", "1")
        self.pair(terminal)
        self.authorise(terminal)
        terminal.answer(r"Link.*Playlist.*> ", PLAYLIST)
        terminal.expect(r"Eine Stunde Ton: NICHT bestanden", timeout=240)
        terminal.expect(r"Aussetzer: 1\b")
        terminal.expect(r"Hänger[^\n]*: 1\b")

    def test_a_silent_next_track_is_found(self):
        self.behave(silent_track_ends=[1])
        terminal = self.run_script("--test", "kopplung", "--test", "uebergang")
        self.pair(terminal)
        self.authorise(terminal)
        self.contexts(terminal)
        terminal.expect(r"Übergang zum nächsten Track: NICHT bestanden", timeout=300)
        terminal.expect(r"stumm")

    def test_a_start_that_ignores_the_offset_or_names_another_context_fails(self):
        self.behave(ignores_offset=["show"], renames_context=True)
        terminal = self.run_script("--test", "kopplung", "--test", "start")
        self.pair(terminal)
        self.authorise(terminal)
        self.contexts(terminal)
        for _ in range(3):
            terminal.answer(r"Track-Nummer.*> ", "2")
            terminal.answer(r"Stelle.*> ", "0:20")
        terminal.expect(r"Playlist, Album und Podcast starten: NICHT bestanden", timeout=120)
        terminal.expect(r"Album: meldet einen anderen Inhalt, Ton nach")
        terminal.expect(r"Podcast: [^\n]*falscher Track; falsche Stelle \(0:0\d statt 0:20\)")

    def test_after_deleting_the_credentials_the_pairing_comes_first_again(self):
        terminal = self.run_script("--test", "kopplung")
        self.pair(terminal)
        terminal.answer(r"Zugangsdaten.*> ", "j")
        terminal.answer(r"entfernen.*> ", "n")
        self.assertEqual(terminal.finish(), 0)
        again = self.run_script("--test", "weiter")
        again.answer(r"API-Key.*> ", API_KEY)
        again.expect(r"noch nicht gekoppelt")
        again.expect(r"Kopplung zu starten")

    def test_removing_soloist_leaves_only_the_report(self):
        terminal = self.run_script("--test", "kopplung")
        self.pair(terminal)
        terminal.answer(r"Zugangsdaten.*> ", "n")
        terminal.answer(r"entfernen.*> ", "j")
        self.assertEqual(terminal.finish(), 0)
        left = {path.name for path in self.state.iterdir()}
        self.assertEqual(left, {"bericht.txt", "results.json", "version.json", "lock"})

    def test_next_to_a_running_bridge_it_does_not_start(self):
        bridge = UNITS / "sanja-soloist.service"
        bridge.touch()
        self.addCleanup(bridge.unlink)
        terminal = self.run_script("--test", "kopplung")
        terminal.expect(re.escape("sudo systemctl stop sanja-bridge.target"))
        self.assertEqual(terminal.finish(), 2)

    def test_without_consent_nothing_is_downloaded(self):
        terminal = self.run_script("--test", "kopplung")
        terminal.answer(r"tippe „ja“.*> ", "nein")
        self.assertNotEqual(terminal.finish(), 0)
        self.assertFalse((self.state / "bin/soloist").exists())

    def test_an_expired_build_is_explained(self):
        self.behave(expired=True)
        terminal = self.run_script("--test", "kopplung")
        self.pair(terminal)
        terminal.expect(r"abgelaufen")


class Aborting(ScriptTest):
    def abort(self, signum: int) -> Terminal:
        self.behave(pairing="never")
        terminal = self.run_script("--test", "kopplung")
        self.pair(terminal)
        terminal.expect(r"Wähle .*Sanja Box")
        self.assertTrue((self.state / "soloist-data").exists())
        self.assertFalse(AVAHI.exists(), "avahi was not stopped for the pairing")
        keep_reading = threading.Thread(target=lambda: terminal.finish(10), daemon=True)
        os.kill(terminal.pid, signum)
        keep_reading.start()
        keep_reading.join()
        self.assert_tidy()
        return terminal

    def test_ctrl_c(self):
        self.assertIn("--aufraeumen", self.abort(signal.SIGINT).shown)
        self.assertFalse((self.state / "run").exists())

    def test_a_lost_ssh_connection(self):
        self.abort(signal.SIGHUP)

    def test_even_a_killed_script_leaves_avahi_running(self):
        self.abort(signal.SIGKILL)

    def test_avahi_that_was_off_stays_off(self):
        AVAHI.unlink()
        terminal = self.run_script("--test", "kopplung")
        self.pair(terminal)
        terminal.expect(r"Kopplung und Neustart: bestanden")
        self.assertFalse(AVAHI.exists())


class SupportedSystem(unittest.TestCase):
    TRIXIE = 'ID=debian\nVERSION_CODENAME=trixie\nPRETTY_NAME="Debian GNU/Linux 13 (trixie)"\n'
    PI = "Raspberry Pi 5 Model B Rev 1.0"

    def test_the_intended_pi(self):
        self.assertIsNone(unsupported(self.TRIXIE, "aarch64", "arm64", self.PI))

    def test_everything_else_is_refused_with_a_reason(self):
        bookworm = self.TRIXIE.replace("trixie", "bookworm")
        self.assertIn("Trixie", unsupported(bookworm, "aarch64", "arm64", self.PI))
        self.assertIn("64", unsupported(self.TRIXIE, "aarch64", "armhf", self.PI))
        self.assertIn("64", unsupported(self.TRIXIE, "armv7l", "armhf", self.PI))
        self.assertIn("Raspberry Pi 5", unsupported(self.TRIXIE, "aarch64", "arm64", "Raspberry Pi 3 Model B"))
        self.assertIn("Raspberry Pi 5", unsupported(self.TRIXIE, "x86_64", "amd64", ""))
