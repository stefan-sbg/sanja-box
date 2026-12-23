"""How many days a build of Soloist has left, from what it says about its version."""

import tempfile
import unittest
from datetime import UTC, datetime
from pathlib import Path

from sanja_bridge import soloist_expiry


def at(text: str) -> datetime:
    return datetime.fromisoformat(text).replace(tzinfo=UTC)


class DaysLeft(unittest.TestCase):
    def test_real_versions_expire_ninety_days_after_their_build_date(self):
        # As people quote them in the issues of spotify/soloist, all built on 2026-12-04.
        for version in (
            "2.0.0.5 build 1796407327 (20261204) (g9ed23c064a) (linux/aarch64)",
            "soloist 2.0.0.4 build 1796385671 (20261204) (g9ed23c064a) (linux/aarch64)\n",
            "Spotify Soloist 2.0.0.5, build 1796407327 (g9ed23c064a, linux aarch64)",
            "soloist 2.0.0.5 build 20261204 (linux/aarch64)",
            "Soloist 2.0.0.5, build 1796407327 (2026-12-04)",
        ):
            with self.subTest(version):
                self.assertEqual(soloist_expiry.days_left(version, at("2027-03-01T00:00")), 4)
                self.assertGreaterEqual(soloist_expiry.days_left(version, at("2027-03-03T23:00")), 1)
                self.assertEqual(soloist_expiry.days_left(version, at("2027-03-05T00:00")), 0)
                self.assertEqual(soloist_expiry.days_left(version, at("2028-01-01T00:00")), 0)

    def test_last_day_counts_as_one(self):
        version = "2.0.0.5 build 1796407327 (20261204)"  # 18:02 UTC, so until 2027-03-04 18:02
        self.assertEqual(soloist_expiry.days_left(version, at("2027-03-04T18:00")), 1)
        self.assertEqual(soloist_expiry.days_left(version, at("2027-03-04T18:05")), 0)

    def test_unreadable_version_is_unknown_and_never_a_false_alarm(self):
        for version in (
            "", "\n", "soloist 2.0.0.5", "stand-in 1", "soloist 2.0.0.5 (g12345678) (linux/aarch64)",
            "build 99999999", "build 20261304", "build 0", "build 20011204", "build 1000000000",
            "build 1796407327 (20250101)",  # contradicts itself
            "1796407327.20261204.5", "\0\ufffd",
        ):  # fmt: skip
            with self.subTest(version):
                self.assertIsNone(soloist_expiry.days_left(version, at("2027-03-01T00:00")))

    def test_build_from_the_future_is_unknown_because_the_clock_is_wrong(self):
        version = "2.0.0.5 build 1796407327 (20261204)"
        self.assertIsNone(soloist_expiry.days_left(version, at("2026-11-01T00:00")))
        self.assertEqual(soloist_expiry.days_left(version, at("2026-12-04T12:00")), 90)

    def test_reads_the_installed_build(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            now = at("2027-03-01T00:00")
            self.assertIsNone(soloist_expiry.installed_days_left(root, now))
            (root / "current").mkdir()
            (root / "current" / "VERSION").write_text("soloist 2.0.0.5 build 1796407327 (20261204)\n")
            self.assertEqual(soloist_expiry.installed_days_left(root, now), 4)
            (root / "current" / "VERSION").write_bytes(b"\xff\xfe")
            self.assertIsNone(soloist_expiry.installed_days_left(root, now))
