"""The whole chain in real time: simulated Soloist, real PulseAudio with the bridge's configuration, the real service
as systemd starts it, and the box's own link and stream code (test/host/chain_box.cpp).

Run by scripts/test-bridge-chain.sh in a container of its own.
"""

import asyncio
import json
import os
import shutil
import sys
import unittest
from pathlib import Path

BRIDGE = Path(__file__).parents[1]
sys.path[:0] = [str(BRIDGE), str(BRIDGE / "test1")]

from simulated_soloist import Behaviour, SimulatedSoloist  # noqa: E402
from tests.test_context import ALBUM, OTHER, make_tracks  # noqa: E402

from chain_test.pulse_sound import PulseSound  # noqa: E402

RUN = Path("/run/sanja-bridge")  # as in system/bridge.pa
STATE = Path("/tmp/state")
HEARD = Path("/tmp/heard.pcm")
PATIENCE_S = 10
SECOND = 44100 * 4


class Chain(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        for directory in (RUN, STATE):
            shutil.rmtree(directory, ignore_errors=True)
            directory.mkdir()
        os.environ |= {"PULSE_SERVER": f"unix:{RUN}/native", "PULSE_SINK": "soloist"}
        self.said: list[list[str]] = []
        await self.start_pulseaudio()
        await self.start_soloist()
        _, service_log = await self.run_service()
        self.addCleanup(lambda: print(service_log.read_text()) if os.environ.get("SHOW_LOG") else None)
        code = await asyncio.create_subprocess_exec(
            sys.executable, "-m", "sanja_bridge", "--state-dir", str(STATE), "code",
            cwd=BRIDGE, stdout=asyncio.subprocess.PIPE,
        )  # fmt: skip
        code = (await code.communicate())[0].decode().strip().replace("-", "")
        self.box = await asyncio.create_subprocess_exec(
            "/build/chain_box", "24725", code, str(HEARD),
            stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
        )  # fmt: skip
        self.addAsyncCleanup(self.end, self.box)
        self.listening = asyncio.create_task(self.listen())
        await self.box_says("ready")

    async def end(self, process) -> None:
        if process.returncode is None:
            process.kill()
        await process.wait()

    async def start_pulseaudio(self) -> None:
        self.pulseaudio = await asyncio.create_subprocess_exec(
            "pulseaudio", "--daemonize=no", "-n", "--exit-idle-time=-1", f"--file={BRIDGE}/system/bridge.pa",
            env={**os.environ, "HOME": str(RUN), "XDG_RUNTIME_DIR": str(RUN), "PULSE_RUNTIME_PATH": str(RUN),
                 "PULSE_STATE_PATH": str(RUN)}, stderr=asyncio.subprocess.DEVNULL,
        )  # fmt: skip
        self.addAsyncCleanup(self.end, self.pulseaudio)
        async with asyncio.timeout(PATIENCE_S):
            while not ((RUN / "native").exists() and (RUN / "soloist.pcm").exists()):
                await asyncio.sleep(0.05)

    async def start_soloist(self, port: int = 24726, track_ms: int = 5000, **behaviour) -> None:
        self.sound = PulseSound()
        library = {ALBUM: make_tracks("album", 3, track_ms), OTHER: make_tracks("other", 3, track_ms)}
        self.soloist = SimulatedSoloist("Sanja Box", self.sound, Behaviour(loading_s=0.1, **behaviour), library)
        self.sound.numbers.track_uri = lambda: self.soloist.current.uri
        await self.soloist.serve("127.0.0.1", port)
        self.addAsyncCleanup(self.soloist.close)

    async def run_service(self):
        log = Path("/tmp/service.log")
        with log.open("w") as output:
            service = await asyncio.create_subprocess_exec(
                sys.executable, "-m", "sanja_bridge", "--state-dir", str(STATE), "serve",
                "--soloist-api", "ws://127.0.0.1:24726", "--sound", str(RUN / "soloist.pcm"),
                cwd=BRIDGE, stderr=output,
            )  # fmt: skip
        self.addAsyncCleanup(self.end, service)
        async with asyncio.timeout(PATIENCE_S):
            while "waiting for the box" not in log.read_text():
                await asyncio.sleep(0.05)
        return service, log

    async def listen(self) -> None:
        async for line in self.box.stdout:
            self.said.append(line.decode().strip().split(maxsplit=2))

    async def box_says(self, what: str, after: int = 0) -> list[str]:
        async with asyncio.timeout(60):
            while True:
                for line in self.said[after:]:
                    if line[1] == what:
                        return line
                await asyncio.sleep(0.01)

    def tell_box(self, *command) -> None:
        self.box.stdin.write((" ".join(map(str, command)) + "\n").encode())

    async def play(self, context: str = ALBUM, index: int = 0, offset_ms: int = 0) -> None:
        self.tell_box("play", context, index, offset_ms)
        await asyncio.sleep(0.1)
        await self.soloist.start(context, index, offset_ms)

    def heard(self, since: int = 0) -> list[tuple[str, int, int]]:
        """What was heard, without the silence that PulseAudio fills up with until a Context has begun."""
        runs = self.sound.numbers.tracks_in(HEARD.read_bytes()[since:])
        contexts = {"": ""} | {uri: uri[:-1] for uri, *_ in runs if uri}
        kept = []
        for number, (uri, first, length) in enumerate(runs):
            follows = runs[number + 1 : number + 2]
            begins = follows and follows[0][1] == 0 and (not kept or contexts[kept[-1][0]] != contexts[follows[0][0]])
            if uri or not begins or length > 4410:
                kept.append((uri, first, length))
        return kept

    async def heard_for(self, seconds: float) -> None:
        size = HEARD.stat().st_size + seconds * SECOND
        async with asyncio.timeout(seconds + PATIENCE_S):
            while HEARD.stat().st_size < size:
                await asyncio.sleep(0.02)

    async def test_whole_context_with_pauses_is_heard_without_a_gap_and_ends(self):
        started = asyncio.get_running_loop().time()
        await self.play()
        await self.heard_for(0.01)
        print(f"first sound after {asyncio.get_running_loop().time() - started:.2f} s, 0.2 s of it simulated")
        for playing_s in (0.3, 3):
            await self.heard_for(playing_s)
            self.tell_box("pause")
            await asyncio.sleep(0.2)
            size = HEARD.stat().st_size
            await asyncio.sleep(1)
            self.assertEqual(HEARD.stat().st_size, size)
            self.assertEqual(self.soloist.status, "paused")
            self.tell_box("resume")
        await self.box_says("ended")
        runs = self.heard()
        self.assertEqual([uri for uri, *_ in runs], [f"spotify:track:album{n}" for n in range(3)], runs)
        self.assertEqual([first for _, first, _ in runs], [0, 0, 0])
        self.assertAlmostEqual(sum(length for *_, length in runs) / 44100, 15, delta=0.3)
        tracks = [line[2] for line in self.said if line[1] == "track"]
        self.assertEqual(tracks, ["0 0 5000", "1 0 5000", "2 0 5000"])
        stats = [json.loads(line[2]) for line in self.said if line[1] == "stats"]
        self.assertEqual(stats[-1]["dropouts"], 0, stats)
        self.assertEqual(self.soloist.status, "paused")

    async def test_soloist_that_hangs_goes_on_and_one_that_stays_silent_is_started_again(self):
        await self.soloist.close()
        said = len(self.said)
        await self.start_soloist(track_ms=20_000, stalls=[[1, 1000], [3, 1000], [3, 1000]])
        await self.box_says("ready", said)
        await self.play()
        away = await self.box_says("away")
        runs = [run for run in self.sound.numbers.tracks_in(HEARD.read_bytes()) if run[0]]
        heard = 0
        for uri, first, length in runs:  # nothing lost or repeated around the first gap
            self.assertEqual((uri, first), ("spotify:track:album0", heard), runs)
            heard += length
        self.assertAlmostEqual(heard / 44100, 3, delta=0.1)
        places = [line for line in self.said if line[1] in ("track", "progress")]
        *_, before, last = places  # the place where the silence began, although it was heard for a while
        # PulseAudio may fill in a little more, which counts as part of the Track.
        self.assertAlmostEqual(int(last[2].split()[1]), heard / 44.1, delta=200)
        self.assertAlmostEqual(int(away[0]) - int(before[0]), 10_000, delta=600)
        await asyncio.sleep(0.3)
        self.assertEqual(self.soloist.status, "paused")

        size = HEARD.stat().st_size
        await self.play(offset_ms=3000)
        await self.heard_for(1)
        self.assertEqual({uri for uri, *_ in self.heard(since=size)}, {"spotify:track:album0"})

    async def test_skips(self):
        await self.play()
        await self.heard_for(1)
        for commands, track, offset_ms in (
            (["next"], 1, 0),
            (["restart"], 1, 0),
            (["next", "previous", "previous"], 0, 0),
            (["pause", "next", "next"], 2, 0),
            (["next"], 2, 1500),  # the last one
        ):
            with self.subTest(commands):
                said = len(self.said)
                started = asyncio.get_running_loop().time()
                for command in commands:
                    self.tell_box(command)
                await asyncio.sleep(0.05)
                size = HEARD.stat().st_size  # silent from here until the new sound
                await self.heard_for(0.01)
                print(f"{' '.join(commands)}: sound after {asyncio.get_running_loop().time() - started:.2f} s")
                await self.heard_for(1.5)
                runs = self.heard(since=size)
                # On a busy computer the simulated Soloist leaves gaps, which are not the point here.
                self.assertEqual({uri for uri, *_ in runs if uri}, {f"spotify:track:album{track}"}, runs)
                index, offset, _ = [line[2] for line in self.said[said:] if line[1] == "track"][-1].split()
                self.assertEqual(int(index), track)
                self.assertAlmostEqual(int(offset), offset_ms, delta=600 if offset_ms else 300)
        await self.box_says("ended")
        self.assertEqual({uri for uri, *_ in self.heard()} - {""}, {f"spotify:track:album{n}" for n in range(3)})

    async def test_other_context_and_a_restart_of_pulseaudio(self):
        await self.play(index=1, offset_ms=2000)
        await self.heard_for(1)
        await self.play(OTHER)
        await self.heard_for(1.5)
        runs = self.heard()
        self.assertEqual([(uri, first) for uri, first, _ in runs],
                         [("spotify:track:album1", 0), ("spotify:track:other0", 0)], runs)  # fmt: skip
        self.tell_box("stop")
        await asyncio.sleep(0.3)

        # systemd restarts Soloist with it.
        await self.soloist.close()
        await self.end(self.pulseaudio)
        for left in RUN.iterdir():
            shutil.rmtree(left) if left.is_dir() else left.unlink()
        await self.start_pulseaudio()
        said = len(self.said)
        await self.start_soloist()
        await self.box_says("ready", said)
        size = HEARD.stat().st_size
        await self.play()
        await self.heard_for(1)
        runs = self.heard(since=size)
        self.assertEqual([(uri, first) for uri, first, _ in runs], [("spotify:track:album0", 0)], runs)

    async def test_only_what_a_card_started_is_heard(self):
        await self.soloist.start(OTHER)  # in a Spotify app
        await asyncio.sleep(1)
        self.assertEqual(self.soloist.status, "paused")
        await self.play()
        await self.heard_for(1)
        await self.soloist.start(OTHER)
        await self.box_says("taken-over")
        size = HEARD.stat().st_size
        await asyncio.sleep(1)
        self.assertEqual(self.soloist.status, "paused")
        self.assertEqual(HEARD.stat().st_size, size)
        self.tell_box("resume")
        await self.play(index=1)
        await self.heard_for(1)
        runs = self.heard()
        self.assertEqual([uri for uri, *_ in runs], ["spotify:track:album0", "spotify:track:album1"], runs)


if __name__ == "__main__":
    unittest.main()
