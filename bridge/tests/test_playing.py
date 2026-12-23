"""Whether something plays, as the update of Soloist asks the service."""

import asyncio
import socket
import tempfile
import threading
import time
import unittest
from pathlib import Path

from sanja_bridge import playing
from sanja_bridge.playing import Playing


class WhetherSomethingPlays(unittest.TestCase):
    now = 1000.0

    def setUp(self):
        self.playing = Playing(clock=lambda: self.now)

    def test_nothing_plays_before_the_first_sound(self):
        self.assertFalse(self.playing.is_playing())

    def test_plays_while_sound_goes_to_the_box(self):
        for _ in range(100):
            self.playing.sound_sent()
            self.now += 10
            self.assertTrue(self.playing.is_playing())

    def test_ends_by_itself_five_minutes_after_the_last_sound(self):
        # Nobody has to say that it stopped, so that cannot be forgotten.
        self.playing.sound_sent()
        self.now += 299
        self.assertTrue(self.playing.is_playing())
        self.now += 2
        self.assertFalse(self.playing.is_playing())


class Asking(unittest.IsolatedAsyncioTestCase):
    now = 1000.0

    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.path = Path(temporary.name) / "playing"

    async def ask(self) -> bool | None:
        return await asyncio.to_thread(playing.ask, self.path, 0.5)

    async def test_the_service_answers(self):
        state = Playing(clock=lambda: self.now)
        async with await playing.answer(self.path, state):
            self.assertIs(await self.ask(), False)
            state.sound_sent()
            self.assertIs(await self.ask(), True)
            self.now += 301
            self.assertIs(await self.ask(), False)

    async def test_the_service_answers_again_after_a_crash_left_the_socket_behind(self):
        with socket.socket(socket.AF_UNIX) as left_behind:
            left_behind.bind(str(self.path))
        async with await playing.answer(self.path, Playing()):
            self.assertIs(await self.ask(), False)

    async def test_unknown_without_a_service(self):
        self.assertIsNone(await self.ask())
        self.path.write_text("not a socket")
        self.assertIsNone(await self.ask())

    async def test_unknown_if_the_service_hangs_or_talks_nonsense(self):
        def serve(server: socket.socket) -> None:
            for reply in (b"", b"maybe\n", b"play", None):
                connection, _ = server.accept()
                with connection:
                    if reply is None:
                        time.sleep(1)
                    else:
                        connection.sendall(reply)

        with socket.socket(socket.AF_UNIX) as server:
            server.bind(str(self.path))
            server.listen()
            thread = threading.Thread(target=serve, args=(server,))
            thread.start()
            for _ in range(4):
                self.assertIsNone(await self.ask())
            await asyncio.to_thread(thread.join)
