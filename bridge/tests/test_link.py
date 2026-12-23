"""The bridge service as a whole, driven by a simulated box over TCP."""

import unittest
from unittest import mock

from sanja_bridge.service import Limits, Service, is_home_address

from .simulated_box import CONTROL, HEARTBEAT, Refused, SimulatedBox

CODE = "ABCDEFGH2345"
WRONG = "ZZZZZZZZ2345"


class LinkTest(unittest.IsolatedAsyncioTestCase):
    now = 1000.0  # what the service takes for the time between attempts

    async def start(self, **limits) -> Service:
        service = Service(CODE, Limits(**limits), clock=lambda: self.now)
        await service.start("127.0.0.1", 0)
        self.addAsyncCleanup(service.stop)
        return service

    def box(self, service: Service, code: str = CODE, version: int = 1) -> SimulatedBox:
        box = SimulatedBox(service.port, code, version)
        self.addCleanup(lambda: hasattr(box, "writer") and box.close())
        return box

    async def refusal(self, box: SimulatedBox) -> Refused:
        with self.assertRaises(Refused) as refused:
            await box.connect()
        return refused.exception


class Pairing(LinkTest):
    async def test_box_with_the_right_code_learns_that_spotify_is_not_logged_in(self):
        service = await self.start()
        box = await self.box(service).connect()
        self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": False})

    async def test_box_is_told_when_the_spotify_login_changes(self):
        service = await self.start()
        box = await self.box(service).connect()
        await box.control()
        service.set_spotify_logged_in(True)
        self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": True})
        later = await self.box(service).connect()
        self.assertEqual(await later.control(), {"type": "spotify", "loggedIn": True})

    async def test_box_learns_how_many_days_soloist_has_left(self):
        service = await self.start()
        service.set_soloist_days_left(14)
        box = await self.box(service).connect()
        self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": False, "soloistDaysLeft": 14})
        service.set_soloist_days_left(14)  # nothing new
        service.set_soloist_days_left(0)
        self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": False, "soloistDaysLeft": 0})
        service.set_soloist_days_left(None)
        self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": False})

    async def test_wrong_code_is_refused(self):
        service = await self.start()
        box = self.box(service, WRONG)
        refusal = await self.refusal(box)
        self.assertEqual(refusal.reason, 2)
        await box.closed()

    async def test_the_right_code_works_again_after_the_wait_for_a_wrong_one(self):
        service = await self.start()
        await self.refusal(self.box(service, WRONG))
        self.now += 1
        await self.box(service).connect()

    async def test_unknown_version_is_refused_with_the_version_the_bridge_speaks(self):
        service = await self.start()
        refusal = await self.refusal(self.box(service, version=2))
        self.assertEqual((refusal.reason, refusal.version), (1, 1))

    async def test_box_that_connects_again_replaces_its_old_connection(self):
        service = await self.start()
        old = await self.box(service).connect()
        new = await self.box(service).connect()
        await old.closed()
        await new.control()
        service.set_spotify_logged_in(True)
        self.assertEqual(await new.control(), {"type": "spotify", "loggedIn": True})


class Strangers(LinkTest):
    async def test_connected_box_stays_when_a_stranger_tries(self):
        service = await self.start()
        box = await self.box(service).connect()
        await box.control()
        await self.refusal(self.box(service, WRONG))
        service.set_spotify_logged_in(True)
        self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": True})

    async def test_after_a_wrong_code_even_the_right_one_has_to_wait(self):
        service = await self.start()
        await self.refusal(self.box(service, WRONG))
        refusal = await self.refusal(self.box(service))
        self.assertEqual((refusal.reason, refusal.retry_after_s), (3, 1))

    async def test_wait_doubles_with_every_wrong_code_up_to_a_minute(self):
        service = await self.start()
        waits = []
        for _ in range(8):
            self.assertEqual((await self.refusal(self.box(service, WRONG))).reason, 2)
            waits.append((await self.refusal(self.box(service))).retry_after_s)
            self.now += waits[-1]
        self.assertEqual(waits, [1, 2, 4, 8, 16, 32, 60, 60])

    async def test_wrong_codes_are_forgotten_after_two_minutes(self):
        service = await self.start()
        for wait in (1, 2, 4):
            await self.refusal(self.box(service, WRONG))
            self.now += wait
        self.now += 120
        await self.refusal(self.box(service, WRONG))
        self.assertEqual((await self.refusal(self.box(service))).retry_after_s, 1)

    async def test_right_code_clears_the_wrong_ones_before_it(self):
        service = await self.start()
        for wait in (1, 2):
            await self.refusal(self.box(service, WRONG))
            self.now += wait
        await self.box(service).connect()
        await self.refusal(self.box(service, WRONG))
        self.assertEqual((await self.refusal(self.box(service))).retry_after_s, 1)

    async def test_guesses_on_parallel_connections_have_to_wait_too(self):
        service = await self.start()
        guesses = [await self.box(service, WRONG).open() for _ in range(3)]
        for box in guesses:
            await box.say_hello()
        reasons = []
        for box in guesses:
            with self.assertRaises(Refused) as refused:
                await box.prove()
            reasons.append(refused.exception.reason)
        self.assertEqual(reasons, [2, 3, 3])

    async def test_connection_that_does_not_prove_the_code_in_time_is_closed(self):
        service = await self.start(handshake_s=0.1)
        silent = await self.box(service).open()
        await silent.closed()
        halfway = await self.box(service).open()
        await halfway.say_hello()
        await halfway.closed()

    async def test_too_many_waiting_connections_displace_the_oldest(self):
        service = await self.start(waiting=3)
        waiting = [await self.box(service).open() for _ in range(4)]
        await waiting[0].closed()
        for box in waiting[1:]:
            await box.say_hello()

    async def test_oversized_frame_is_not_read_before_the_code_is_proved(self):
        service = await self.start(handshake_s=60)
        box = await self.box(service).open()
        box.writer.write(bytes.fromhex("0100010100000000"))  # announces 257 bytes
        await box.closed()

    async def test_something_that_is_not_a_box_is_closed(self):
        service = await self.start()
        box = await self.box(service).open()
        box.writer.write(b"GET / HTTP/1.1\r\n\r\n")
        await box.closed()

    async def test_connection_from_outside_the_home_network_is_closed(self):
        service = await self.start(handshake_s=60)
        with mock.patch("sanja_bridge.service.is_home_address", return_value=False):
            box = await self.box(service).open()
            await box.closed()

    async def test_only_addresses_of_the_home_network_are_served(self):
        for address, served in (
            ("192.168.1.20", True),
            ("10.0.0.7", True),
            ("127.0.0.1", True),
            ("8.8.8.8", False),
            ("not an address", False),
        ):
            with self.subTest(address):
                self.assertEqual(is_home_address(address), served)


class OpenLink(LinkTest):
    async def test_both_sides_hear_heartbeats_while_nothing_else_is_sent(self):
        service = await self.start(heartbeat_s=0.02, silence_s=0.2)
        box = await self.box(service).connect()
        await box.control()
        for _ in range(20):  # twice as long as the bridge would wait in silence
            self.assertEqual(await box.receive(), (HEARTBEAT, b""))
            box.send(HEARTBEAT)

    async def test_box_that_falls_silent_is_given_up(self):
        service = await self.start(heartbeat_s=0.02, silence_s=0.1)
        box = await self.box(service).connect()
        await box.closed()

    async def test_unknown_frames_and_messages_are_ignored(self):
        service = await self.start()
        box = await self.box(service).connect()
        await box.control()
        box.send(0x7F, b"later", stream=9)
        box.send(CONTROL, b'{"type": "from-a-later-version"}')
        box.send(CONTROL, b"[]")
        service.set_spotify_logged_in(True)
        self.assertEqual(await box.control(), {"type": "spotify", "loggedIn": True})

    async def test_oversized_frame_closes_the_connection(self):
        service = await self.start()
        box = await self.box(service).connect()
        box.send(CONTROL, bytes(4097))
        await box.closed()

    async def test_malformed_control_message_closes_the_connection(self):
        service = await self.start()
        box = await self.box(service).connect()
        box.send(CONTROL, b"{")
        await box.closed()

    async def test_box_gets_back_in_after_the_bridge_restarted(self):
        service = await self.start()
        box = await self.box(service).connect()
        await service.stop()
        await box.closed()
        await self.box(await self.start()).connect()

    async def test_code_is_never_logged(self):
        with self.assertLogs("sanja_bridge", "DEBUG") as logs:
            service = await self.start()
            await self.refusal(self.box(service, WRONG))
            self.now += 60
            await self.box(service).connect()
        self.assertNotIn(CODE, "".join(logs.output))
