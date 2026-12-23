"""The link format against the test vectors shared with the box (api/bridge-link.json)."""

import json
import unittest
from pathlib import Path

from sanja_bridge import link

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


if __name__ == "__main__":
    unittest.main()
