"""The stand-in for Soloist against the published WebSocket API."""

import asyncio
import json
import unittest

from websockets.asyncio.client import connect

from simulated_soloist import Behaviour, SilentClock, SimulatedSoloist
from simulated_soloist.library import ALBUM, PLAYLIST

PATIENCE_S = 10


class Listener:
    def __init__(self, socket):
        self.socket = socket

    async def until(self, kind: str, **fields) -> dict:
        async with asyncio.timeout(PATIENCE_S):
            while True:
                event = json.loads(await self.socket.recv())
                if event["type"] == kind and all(event.get(key) == value for key, value in fields.items()):
                    return event

    async def send(self, command: str, **fields) -> None:
        await self.socket.send(json.dumps({"type": "command", "command": command, **fields}))


class SimulatedSoloistTest(unittest.IsolatedAsyncioTestCase):
    async def soloist(self, logged_in=True, **behaviour) -> tuple[SimulatedSoloist, Listener]:
        soloist = SimulatedSoloist("Sanja Box", SilentClock(speed=20), Behaviour(loading_s=0.02, **behaviour))
        soloist.logged_in = logged_in
        await soloist.serve("127.0.0.1", 0)
        self.addAsyncCleanup(soloist.close)
        socket = await connect(f"ws://127.0.0.1:{soloist.port}")
        self.addAsyncCleanup(socket.close)
        return soloist, Listener(socket)

    async def test_the_first_event_tells_the_login_state(self):
        _, listener = await self.soloist(logged_in=False)
        first = json.loads(await listener.socket.recv())
        self.assertEqual(
            first, {"type": "auth_state", "logged_in": False, "is_active": False, "device_name": "Sanja Box"}
        )
        await listener.send("pause")
        self.assertEqual((await listener.until("error"))["message"], "command requires authentication")

    async def test_a_start_reports_context_track_and_position(self):
        soloist, listener = await self.soloist()
        await soloist.start(ALBUM, 1, 5000)
        self.assertEqual((await listener.until("context_changed"))["context"]["uri"], ALBUM)
        self.assertEqual(
            (await listener.until("track_changed"))["item"]["uri"], soloist.library[ALBUM][1].uri
        )
        await listener.until("playback_changed", status="buffering")
        await listener.until("playback_changed", status="playing")
        state = await listener.until("playback_state", status="playing")
        self.assertGreaterEqual(state["position"]["position_ms"], 5000)
        self.assertEqual(state["position"]["speed"], 1.0)

    async def test_pause_play_and_skip(self):
        soloist, listener = await self.soloist()
        await soloist.start(PLAYLIST, 0, 0)
        await listener.until("playback_changed", status="playing")
        await listener.send("pause")
        await listener.until("playback_changed", status="paused")
        await listener.until("command_result", command="pause")
        await listener.send("play")
        await listener.until("playback_changed", status="playing")
        await listener.send("skip_next")
        self.assertEqual(
            (await listener.until("track_changed"))["item"]["uri"], soloist.library[PLAYLIST][1].uri
        )

    async def test_autoplay_follows_the_last_track(self):
        soloist, listener = await self.soloist()
        last = len(soloist.library[ALBUM]) - 1
        await soloist.start(ALBUM, last, 0)
        queue = await listener.until("queue_changed")
        self.assertEqual({entry["source"] for entry in queue["upcoming"]}, {"autoplay"})
        await listener.until("track_changed")
        following = (await listener.until("track_changed"))["item"]["uri"]
        self.assertNotIn(following, [track.uri for track in soloist.library[ALBUM]])

    async def test_without_autoplay_the_context_just_ends(self):
        soloist, listener = await self.soloist(autoplay=False)
        await soloist.start(ALBUM, len(soloist.library[ALBUM]) - 1, 0)
        await listener.until("playback_changed", status="playing")
        await listener.until("playback_changed", status="paused")

    async def test_a_stuck_skip_stays_in_buffering_until_play(self):
        soloist, listener = await self.soloist(stuck_skips=[1])
        await soloist.start(PLAYLIST, 0, 0)
        await listener.until("playback_changed", status="playing")
        await listener.send("skip_next")
        await listener.until("playback_changed", status="buffering")
        with self.assertRaises(TimeoutError):
            async with asyncio.timeout(0.5):
                await listener.until("playback_changed", status="playing")
        await listener.send("play")
        await listener.until("playback_changed", status="playing")
