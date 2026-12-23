"""The installation as a Parent sees it, on a machine with systemd.

Run by scripts/test-install-bridge.sh as root in a container of its own; it
changes the whole system. The tests build on each other and run by name.
"""

import fcntl
import json
import os
import pty
import re
import select
import signal
import stat
import subprocess
import tarfile
import time
import unittest
from pathlib import Path

HERE = Path(__file__).parent
INSTALLER = HERE.parent / "install.sh"
ARCHIVE = Path("/tmp/stand-in.tar.gz")
STATE = Path("/var/lib/sanja-bridge")
SOLOIST = STATE / "soloist"
UNITS = ("sanja-pulseaudio", "sanja-bridge", "sanja-soloist")
KEY = "a-secret-key-for-the-test"
CODE = re.compile(r"\b(?:[A-HJ-NP-Z2-9]{4}-){2}[A-HJ-NP-Z2-9]{4}\b")
BEFORE_POWER_CUT = Path("/var/tmp/code")
PATIENCE_S = 30


class Terminal:
    """A command on a terminal of its own, and a person typing."""

    def __init__(self, *command: str | Path, **environment: str):
        self.pid, self._fd = pty.fork()
        if self.pid == 0:
            os.execvpe(command[0], [str(part) for part in command], {**os.environ, "LANG": "C.UTF-8", **environment})
        self.output = ""
        self._seen = 0

    def _read(self, timeout_s: float) -> bool:
        if not select.select([self._fd], [], [], timeout_s)[0]:
            raise AssertionError(f"nothing for {timeout_s} s after:\n{self.output}")
        try:
            data = os.read(self._fd, 4096)
        except OSError:  # the other end is closed
            data = b""
        self.output += data.decode(errors="replace")
        return bool(data)

    def expect(self, text: str, timeout_s: float = 180) -> "Terminal":
        while text not in self.output[self._seen :]:
            if not self._read(timeout_s):
                raise AssertionError(f"ended without {text!r}:\n{self.output}")
        self._seen = self.output.index(text, self._seen) + len(text)
        return self

    def type(self, text: str) -> "Terminal":
        time.sleep(0.2)  # until the prompt has switched the echo off
        os.write(self._fd, text.encode())
        return self

    def end(self) -> int:
        while self._read(300):
            pass
        os.close(self._fd)
        return os.waitstatus_to_exitcode(os.waitpid(self.pid, 0)[1])


def run(*command: str | Path) -> str:
    return subprocess.run(command, capture_output=True, text=True).stdout.strip()


def active(unit: str) -> bool:
    return run("systemctl", "is-active", unit) == "active"


def pid(unit: str) -> int:
    return int(run("systemctl", "show", "-P", "MainPID", unit))


def eventually(condition, message: str = "") -> None:
    deadline = time.monotonic() + PATIENCE_S
    while not condition():
        if time.monotonic() > deadline:
            raise AssertionError(message or "did not happen")
        time.sleep(0.1)


def install(archive: Path = ARCHIVE) -> Terminal:
    return Terminal("bash", INSTALLER, SANJA_TEST_SOLOIST_ARCHIVE=str(archive))


def pack(path: Path, program: str) -> Path:
    script = path.with_suffix(".py")
    script.write_text(program)
    script.chmod(0o755)
    with tarfile.open(path, "w:gz") as tar:
        tar.add(script, "soloist")
    return path


class InstalledBridge(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stand_in = (HERE / "stand_in_soloist.py").read_text()
        pack(ARCHIVE, cls.stand_in)

    def assertRunning(self):
        for unit in UNITS:
            eventually(lambda unit=unit: active(unit), f"{unit} does not run")
        eventually(lambda: self.started().get("pid") == pid("sanja-soloist"), "Soloist did not start")
        eventually(lambda: active("avahi-daemon"), "Avahi does not run")

    def started(self) -> dict:
        try:
            return json.loads((SOLOIST / "test-started").read_text())
        except OSError:
            return {}

    def code(self) -> str:
        return CODE.search(run("sanja-bridge", "code"))[0]

    def pairing(self) -> Terminal:
        (SOLOIST / "test-pairing").unlink(missing_ok=True)  # of an aborted one
        return self.assertPairing(Terminal("sanja-bridge", "spotify"))

    def assertPairing(self, terminal: Terminal) -> Terminal:
        terminal.expect("Strg+C")
        eventually((SOLOIST / "test-pairing").exists, "pairing did not start")
        self.assertFalse(active("avahi-daemon"))
        self.assertFalse(active("sanja-soloist"))
        return terminal


class Installation(InstalledBridge):
    def test_01_nothing_happens_without_consent(self):
        terminal = install()
        terminal.expect("https://www.spotify.com/legal/end-user-agreement/").expect("[j/N]").type("\n")
        self.assertNotEqual(terminal.end(), 0)
        self.assertFalse(Path("/opt/sanja-bridge").exists())
        self.assertNotIn("sanja-bridge", Path("/etc/passwd").read_text())

    def test_02_needs_a_person_at_a_terminal(self):
        result = subprocess.run(["bash", INSTALLER], stdin=subprocess.DEVNULL, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(Path("/opt/sanja-bridge").exists())

    def test_02b_stand_in_is_refused_outside_a_container(self):
        real_machine = Path("/var/tmp/real-machine/systemd-detect-virt")  # /tmp is mounted noexec
        real_machine.parent.mkdir()
        real_machine.write_text("#!/bin/sh\nexit 1\n")
        real_machine.chmod(0o755)
        path = f"{real_machine.parent}:{os.environ['PATH']}"
        terminal = Terminal("bash", INSTALLER, SANJA_TEST_SOLOIST_ARCHIVE=str(ARCHIVE), PATH=path)
        terminal.expect("nur für Tests")
        self.assertNotEqual(terminal.end(), 0)
        self.assertFalse(Path("/opt/sanja-bridge").exists())

    def test_03_installs(self):
        terminal = install().expect("KEIN ECHTES SOLOIST").expect("[j/N]").type("j\n")
        terminal.expect("https://developer.spotify.com/dashboard/soloist").expect("unsichtbar").type(f"{KEY}\n")
        self.assertPairing(terminal.expect("[J/n]").type("\n")).type("\x03")  # not now
        self.assertEqual(terminal.end(), 0, terminal.output)
        self.assertNotIn(KEY, terminal.output)
        self.assertRunning()
        self.assertIn(self.code(), terminal.output)

    def test_04_key_is_stored_for_the_service_only_and_logged_nowhere(self):
        self.assertEqual((SOLOIST / "api-key").read_text(), KEY)
        for path in [STATE, *STATE.rglob("*")]:
            self.assertEqual(path.owner(), "sanja-bridge", path)
            self.assertEqual(stat.S_IMODE(path.stat().st_mode) & 0o077, 0, path)
        self.assertNotIn(KEY, run("journalctl", "--no-pager", "-o", "cat"))
        logs = subprocess.run(["grep", "-rl", KEY, "/var/log", "/etc", "/opt", "/tmp"], capture_output=True, text=True)
        self.assertEqual(logs.stdout, "")

    def test_05_soloist_is_started_as_agreed(self):
        started = self.started()
        self.assertEqual(started["device_name"], "Sanja Box")
        self.assertEqual(started["initial_volume"], 100)
        self.assertTrue(started["volume_passthrough"])
        self.assertTrue(started["ws"].startswith("127.0.0.1:"))
        self.assertTrue(started["cache_dir"].startswith("/run/"))  # nothing Spotify sends is stored
        self.assertEqual(started["environment"]["PULSE_SINK"], "soloist")

    def test_06_only_the_service_listens_to_the_network_and_nothing_runs_as_root(self):
        for unit in UNITS:
            status = Path(f"/proc/{pid(unit)}/status").read_text()
            uids = re.search(r"^Uid:\s+(.*)$", status, re.M)[1].split()
            self.assertEqual(set(uids), {run("id", "-u", "sanja-bridge")}, unit)
            self.assertRegex(status, r"(?m)^CapEff:\s+0+$")
        listening = {line.split()[3] for line in run("ss", "-Hltn").splitlines()}
        self.assertIn("0.0.0.0:24725", listening)
        self.assertIn(self.started()["ws"], listening)
        self.assertEqual({a for a in listening if not a.startswith(("127.", "[::1]"))}, {"0.0.0.0:24725"})

    def test_07_sound_reaches_the_pipe(self):
        environment = self.started()["environment"]
        subprocess.run(["apt-get", "install", "-y", "-q", "--no-install-recommends", "pulseaudio-utils"],
                       check=True, capture_output=True)  # fmt: skip
        Path("/tmp/tone").write_bytes(b"\x34\x12" * 2 * 44100 * 3)
        player = subprocess.Popen(
            ["runuser", "-u", "sanja-bridge", "--", "env", f"PULSE_SERVER={environment['PULSE_SERVER']}",
             f"PULSE_SINK={environment['PULSE_SINK']}", "/usr/bin/pacat", "--raw", "--format=s16le", "--rate=44100",
             "--channels=2", "/tmp/tone"],
            stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )  # fmt: skip
        try:
            with open("/run/sanja-bridge/soloist.pcm", "rb") as pipe:
                collected = b""
                while b"\x34\x12" not in collected and len(collected) < 1_000_000:
                    collected += pipe.read(4096)
            self.assertIn(b"\x34\x12", collected)
        finally:
            player.kill()
            player.wait()

    def test_07b_service_has_made_the_pipe_small_before_soloist_starts(self):
        def size() -> int:
            pipe = os.open("/run/sanja-bridge/soloist.pcm", os.O_RDONLY | os.O_NONBLOCK)
            try:
                return fcntl.fcntl(pipe, fcntl.F_GETPIPE_SZ)
            finally:
                os.close(pipe)

        self.assertEqual(size(), 4096)
        self.assertEqual(run("systemctl", "show", "-P", "Type", "sanja-bridge"), "notify")
        service = pid("sanja-bridge")
        run("systemctl", "restart", "sanja-pulseaudio")  # which makes a new pipe
        eventually(lambda: size() == 4096)
        self.assertEqual(pid("sanja-bridge"), service)
        self.assertRunning()

    def test_08_box_finds_the_bridge(self):
        eventually(lambda: "24725" in run("avahi-browse", "-rpt", "_sanja-bridge._tcp"))

    def test_09_everything_comes_back_after_a_crash(self):
        for unit in UNITS:
            with self.subTest(unit):
                former = pid(unit)
                os.kill(former, signal.SIGKILL)
                eventually(lambda unit=unit, former=former: pid(unit) not in (0, former), f"{unit} stays away")
                self.assertRunning()

    def test_10_soloist_restarts_with_pulseaudio(self):
        for how in ("crash", "restart"):
            with self.subTest(how):
                soloist, pulseaudio = pid("sanja-soloist"), pid("sanja-pulseaudio")
                if how == "crash":
                    os.kill(pulseaudio, signal.SIGKILL)
                else:
                    run("systemctl", "restart", "sanja-pulseaudio")
                eventually(lambda s=soloist: pid("sanja-soloist") not in (0, s), "Soloist was not restarted")
                self.assertRunning()

    def test_11_expired_soloist_is_not_started_again_and_again(self):
        (SOLOIST / "test-expired").touch()
        run("systemctl", "restart", "sanja-soloist")
        eventually(lambda: run("systemctl", "is-active", "sanja-soloist") == "failed")
        time.sleep(12)  # longer than the pause before a restart
        self.assertEqual(run("systemctl", "is-active", "sanja-soloist"), "failed")
        self.assertIn("abgelaufen", run("sanja-bridge", "status"))
        (SOLOIST / "test-expired").unlink()
        run("systemctl", "restart", "sanja-soloist")
        self.assertRunning()

    def test_12_connects_to_spotify(self):
        terminal = self.pairing()
        (SOLOIST / "test-chosen").touch()
        self.assertEqual(terminal.end(), 0, terminal.output)
        self.assertRunning()
        self.assertTrue((SOLOIST / "session").exists())
        eventually(lambda: "24725" in run("avahi-browse", "-rpt", "_sanja-bridge._tcp"))

    def test_13_everything_runs_again_after_an_aborted_connection(self):
        def ctrl_c(terminal):
            terminal.type("\x03")

        def closed_window(terminal):
            os.kill(terminal.pid, signal.SIGHUP)

        def killed(terminal):  # nothing left to clean up but systemd, once Soloist gives up
            os.kill(terminal.pid, signal.SIGKILL)
            os.kill(pid("sanja-soloist-pair"), signal.SIGKILL)

        for abort in (ctrl_c, closed_window, killed):
            with self.subTest(abort.__name__):
                terminal = self.pairing()
                abort(terminal)
                self.assertNotEqual(terminal.end(), 0)
                self.assertRunning()
                self.assertFalse(active("sanja-soloist-pair"))
                self.assertTrue((SOLOIST / "session").exists())

    def test_13b_connecting_ends_by_itself_when_nobody_is_left_to_abort_it(self):
        sooner = Path("/run/systemd/system/sanja-soloist-pair.service.d/test.conf")
        sooner.parent.mkdir(parents=True)
        sooner.write_text("[Service]\nTimeoutStartSec=5\n")
        run("systemctl", "daemon-reload")
        terminal = self.pairing()
        os.kill(terminal.pid, signal.SIGKILL)
        terminal.end()
        self.assertRunning()
        sooner.unlink()
        run("systemctl", "daemon-reload")

    def test_13c_systemd_understands_every_unit(self):
        units = sorted(Path("/etc/systemd/system").glob("sanja-*.*"))
        self.assertEqual(len(units), 5)
        result = subprocess.run(["systemd-analyze", "verify", "--man=no", *units], capture_output=True, text=True)
        self.assertEqual("\n".join(line for line in result.stderr.splitlines() if "sanja-" in line), "")

    def test_14_again_updates_and_keeps_code_key_and_login(self):
        code = self.code()
        newer = pack(Path("/tmp/newer.tar.gz"), self.stand_in.replace("stand-in 1", "stand-in 2"))
        Path("/opt/sanja-bridge/service/sanja_bridge/service.py").unlink()
        Path("/etc/systemd/system/sanja-soloist.service").unlink()
        terminal = install(newer)
        self.assertEqual(terminal.end(), 0, terminal.output)  # asks nothing
        self.assertRunning()
        self.assertEqual(self.code(), code)
        self.assertIn(code, terminal.output)
        self.assertEqual((SOLOIST / "api-key").read_text(), KEY)
        self.assertTrue((SOLOIST / "session").exists())
        self.assertIn("stand-in 2", run("sanja-bridge", "status"))

    def test_15_again_with_a_broken_build_keeps_the_old_one(self):
        terminal = install(pack(Path("/tmp/broken.tar.gz"), "#!/bin/sh\nexit 1\n"))
        terminal.expect("bisherige")
        self.assertEqual(terminal.end(), 0, terminal.output)
        self.assertRunning()
        self.assertIn("stand-in 2", run("sanja-bridge", "status"))

    def test_16_replaces_the_key(self):
        terminal = Terminal("sanja-bridge", "key").expect("unsichtbar").type("with a space\n")
        terminal.expect("unsichtbar").type("another-key\n")
        self.assertEqual(terminal.end(), 0, terminal.output)
        self.assertNotIn("another-key", terminal.output)
        self.assertEqual((SOLOIST / "api-key").read_text(), "another-key")
        self.assertRunning()
        BEFORE_POWER_CUT.write_text(self.code())


class AfterPowerCut(InstalledBridge):
    """Run after the container was killed and started again; ends with nothing installed."""

    def test_17_runs_again_by_itself_with_code_and_login(self):
        self.assertRunning()
        self.assertEqual(self.code(), BEFORE_POWER_CUT.read_text())
        self.assertTrue((SOLOIST / "session").exists())
        eventually(lambda: "24725" in run("avahi-browse", "-rpt", "_sanja-bridge._tcp"))

    def test_18_uninstall_keeps_code_and_login_unless_told_otherwise(self):
        code = self.code()
        terminal = Terminal("sanja-bridge", "uninstall").expect("[j/N]").type("j\n").expect("[j/N]").type("\n")
        self.assertEqual(terminal.end(), 0, terminal.output)
        for unit in UNITS:
            self.assertFalse(active(unit))
        self.assertFalse(Path("/opt/sanja-bridge").exists())
        self.assertEqual(run("sh", "-c", "ls /etc/systemd/system | grep sanja"), "")
        self.assertTrue((SOLOIST / "session").exists())

        terminal = install()
        self.assertEqual(terminal.end(), 0, terminal.output)
        self.assertRunning()
        self.assertEqual(self.code(), code)

    def test_19_uninstall_removes_everything_on_request(self):
        terminal = Terminal("sanja-bridge", "uninstall").expect("[j/N]").type("j\n").expect("[j/N]").type("j\n")
        self.assertEqual(terminal.end(), 0, terminal.output)
        self.assertFalse(STATE.exists())
        self.assertNotIn("sanja-bridge", Path("/etc/passwd").read_text())
        self.assertFalse(Path("/usr/local/bin/sanja-bridge").is_symlink())


if __name__ == "__main__":
    unittest.main()
