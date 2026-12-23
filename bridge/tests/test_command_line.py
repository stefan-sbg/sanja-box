"""The bridge as it is run by hand: real processes, a real state directory.

A stand-in for avahi-publish-service writes down how it was called, so the
simulated box learns the port the way a real one does: from the announcement.
"""

import asyncio
import os
import re
import time
import signal
import socket
import stat
import sys
import tempfile
import unittest
from pathlib import Path

from sanja_bridge import playing

from .simulated_box import PATIENCE_S, SimulatedBox

BRIDGE = Path(__file__).parents[1]
ANNOUNCER = """#!/bin/sh
echo $$ "$@" >> "$ANNOUNCEMENTS"
exec sleep 60
"""


class CommandLine(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.home = Path(temporary.name)
        self.state = self.home / "state"
        self.announcements = self.home / "announcements"
        announcer = self.home / "bin" / "avahi-publish-service"
        announcer.parent.mkdir()
        announcer.write_text(ANNOUNCER)
        announcer.chmod(0o755)

    async def run_bridge(self, *arguments: str, path: str | None = None, **environment: str):
        return await asyncio.create_subprocess_exec(
            sys.executable, "-m", "sanja_bridge", "--state-dir", str(self.state), *arguments,
            cwd=BRIDGE,
            env={
                "PATH": path or f"{self.home / 'bin'}:{os.environ['PATH']}",
                "ANNOUNCEMENTS": str(self.announcements),
                **environment,
            },
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.STDOUT,
        )  # fmt: skip

    async def code(self) -> str:
        output, _ = await (await self.run_bridge("code")).communicate()
        return output.decode().strip()

    async def serve(self, *arguments: str, **environment: str):
        bridge = await self.run_bridge("serve", "--port", "0", *arguments, **environment)
        self.addCleanup(lambda: bridge.returncode is None and bridge.kill())
        return bridge

    async def announcement(self, number: int = 1) -> list[str]:
        """The arguments of the number-th announcement."""
        async with asyncio.timeout(PATIENCE_S):
            while True:
                lines = self.announcements.read_text().splitlines() if self.announcements.exists() else []
                if len(lines) >= number:
                    return lines[number - 1].split()
                await asyncio.sleep(0.01)

    async def port(self, number: int = 1) -> int:
        return int((await self.announcement(number))[-2])

    async def stop(self, bridge) -> str:
        bridge.send_signal(signal.SIGTERM)
        output, _ = await asyncio.wait_for(bridge.communicate(), PATIENCE_S)
        self.assertEqual(bridge.returncode, 0, output)
        return output.decode()

    async def test_code_is_random_easy_to_type_and_stays(self):
        code = await self.code()
        self.assertRegex(code, r"^([A-HJ-NP-Z2-9]{4}-){2}[A-HJ-NP-Z2-9]{4}$")
        self.assertEqual(await self.code(), code)
        (self.state / "pairing-code").unlink()
        self.assertNotEqual(await self.code(), code)

    async def test_only_the_owner_can_read_the_code(self):
        await self.code()
        self.assertEqual(stat.S_IMODE((self.state / "pairing-code").stat().st_mode), 0o600)

    async def test_box_pairs_and_gets_back_in_after_a_restart(self):
        code = (await self.code()).replace("-", "")
        for run in (1, 2):
            bridge = await self.serve()
            box = await SimulatedBox(await self.port(run), code).connect()
            self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": False})
            box.close()
            await self.stop(bridge)

    async def test_box_learns_the_days_soloist_has_left_from_the_installed_build(self):
        build = self.home / "soloist" / "current"
        build.mkdir(parents=True)
        (build / "VERSION").write_text(f"soloist 2.0.0.5 build {int(time.time()) - 80 * 86400}\n")
        bridge = await self.serve("--soloist", str(self.home / "soloist"))
        box = await SimulatedBox(await self.port(), (await self.code()).replace("-", "")).connect()
        self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": False, "soloistDaysLeft": 10})
        box.close()
        await self.stop(bridge)

    async def test_bridge_tells_the_update_whether_something_plays(self):
        path = self.home / "playing"
        bridge = await self.serve("--playing-socket", str(path))
        await self.announcement()
        self.assertIs(await asyncio.to_thread(playing.ask, path), False)
        await self.stop(bridge)
        self.assertIsNone(await asyncio.to_thread(playing.ask, path))

    async def test_bridge_announces_itself_until_it_stops(self):
        bridge = await self.serve()
        pid, *arguments, _port, version = await self.announcement()
        self.assertEqual(arguments, ["Sanja", "Bridge", "_sanja-bridge._tcp"])
        self.assertEqual(version, "version=1")
        await self.stop(bridge)
        with self.assertRaises(ProcessLookupError):
            os.kill(int(pid), 0)

    async def test_announcement_is_renewed_when_it_ends(self):
        bridge = await self.serve()
        os.kill(int((await self.announcement())[0]), signal.SIGTERM)
        await self.announcement(2)
        await self.stop(bridge)

    async def test_bridge_serves_and_says_why_nobody_finds_it_without_avahi(self):
        bridge = await self.run_bridge("serve", "--port", "0", path="/nowhere")
        async with asyncio.timeout(PATIENCE_S):
            while b"avahi-utils" not in (line := await bridge.stdout.readline()):
                self.assertTrue(line)
        await self.stop(bridge)

    async def test_serving_never_writes_the_code_into_a_log(self):
        bridge = await self.serve()
        await self.announcement()
        output = await self.stop(bridge)
        self.assertIn("sanja_bridge code", output)  # how to see it
        self.assertNotIn(await self.code(), output)
        self.assertNotIn((await self.code()).replace("-", ""), output)

    async def notified(self, sound: Path) -> socket.socket:
        """The service with this pipe; the socket is where it tells systemd that it is ready."""
        systemd = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(systemd.close)
        systemd.bind(str(self.home / "notify"))
        systemd.setblocking(False)
        bridge = await self.serve("--soloist-api", "ws://127.0.0.1:1", "--sound", str(sound),
                                  NOTIFY_SOCKET=str(self.home / "notify"))  # fmt: skip
        self.addAsyncCleanup(self.stop, bridge)
        return systemd

    async def test_systemd_learns_that_it_is_ready_once_the_pipe_is_open(self):
        sound = self.home / "soloist.pcm"
        systemd = await self.notified(sound)
        await self.announcement()
        await asyncio.sleep(0.5)
        with self.assertRaises(BlockingIOError):
            systemd.recv(100)
        os.mkfifo(sound)
        async with asyncio.timeout(PATIENCE_S):
            self.assertEqual(await asyncio.get_running_loop().sock_recv(systemd, 100), b"READY=1")

    async def test_damaged_code_is_reported_and_kept(self):
        self.state.mkdir()
        (self.state / "pairing-code").write_text("ABC\n")
        for command in ("code", "serve"):
            process = await self.run_bridge(command)
            output, _ = await process.communicate()
            self.assertNotEqual(process.returncode, 0)
            self.assertTrue(re.search("pairing-code", output.decode()), output)
            self.assertNotIn("Traceback", output.decode())
        self.assertEqual((self.state / "pairing-code").read_text(), "ABC\n")
