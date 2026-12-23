"""The link format against the test vectors shared with the box (api/bridge-link.json)."""

import json
import unittest
from pathlib import Path

from sanja_bridge import link
from sanja_bridge.reports import Reports
from sanja_bridge.service import _skip_of
from sanja_bridge.skipping import NEXT, Place

VECTORS = json.loads((Path(__file__).parents[2] / "api" / "bridge-link.json").read_text())


class SharedVectors(unittest.TestCase):
    def test_frames_are_written_as_the_box_reads_them(self):
        for vector in VECTORS["frames"]:
            with self.subTest(vector["name"]):
                payload = bytes.fromhex(vector["payload"])
                self.assertEqual(link.frame(vector["type"], payload, vector["stream"]).hex(), vector["bytes"])

    def test_handshake_frames(self):
        shared = VECTORS["handshake"]
        box = bytes.fromhex(shared["boxNonce"])
        bridge = bytes.fromhex(shared["bridgeNonce"])
        self.assertEqual(link.hello(box).hex(), shared["hello"])
        self.assertEqual(link.challenge(bridge).hex(), shared["challenge"])
        proof = link.box_proof(shared["code"], box, bridge)
        self.assertEqual(link.frame(link.PROOF, proof).hex(), shared["proof"])
        welcome = link.bridge_proof(shared["code"], box, bridge)
        self.assertEqual(link.frame(link.WELCOME, welcome).hex(), shared["welcome"])

    def test_refusals(self):
        for vector in VECTORS["refusals"]:
            with self.subTest(vector["name"]):
                self.assertEqual(link.refused(vector["reason"], vector["retryAfterS"]).hex(), vector["bytes"])

    def test_frames_of_a_stream(self):
        shared = VECTORS["stream"]
        self.assertEqual(link.track_marker(1, index=4, offset_ms=30000, duration_ms=60000).hex(), shared["track"])
        self.assertEqual(link.end_marker(1).hex(), shared["end"])
        for name, type in (("tone", link.CONTROL), ("credit", link.CREDIT), ("stats", link.CONTROL)):
            header = bytes.fromhex(shared[name])[:8]
            self.assertEqual((header[0], header[4:]), (type, b"\0\0\0\1"), name)
        payload = {name: bytes.fromhex(frame)[8:] for name, frame in shared.items()}
        self.assertEqual(link.credit_bytes(payload["credit"]), 396900)
        self.assertEqual(link.control_message(payload["tone"]), {"type": "tone"})
        self.assertEqual(link.control_message(payload["stop"]), {"type": "stop"})
        self.assertEqual(_skip_of(link.control_message(payload["skip"])), (NEXT, Place(4, 30500)))
        with self.assertLogs("sanja_bridge.reports", "INFO") as logs:
            Reports().log(link.control_message(payload["stats"]))
        self.assertIn("signal -60 dBm", logs.output[0])


if __name__ == "__main__":
    unittest.main()
