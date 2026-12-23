"""The parts of the script a Parent's input and Spotify's answers go through."""

import json
import stat
import tempfile
import unittest
import urllib.error
import urllib.request
from pathlib import Path

from simulated_soloist.library import ALBUM, LIBRARY, PLAYLIST, SHOW
from simulated_soloist.web_api import SimulatedWebApi
from soloist_test.links import parse_context, parse_offset
from soloist_test.privacy import Anonymiser, redact
from soloist_test.report import FAIL, PASS, TRIAL, UNCLEAR, Report, Result
from soloist_test.spotify import NotAuthorised, WebApi

ID = "4aawyAB9vmqN3uQ7FjRGTy"


class Links(unittest.TestCase):
    def test_what_the_spotify_app_shares_is_understood(self):
        for text in (
            f"https://open.spotify.com/album/{ID}?si=abc",
            f"open.spotify.com/intl-de/album/{ID}",
            f" spotify:album:{ID} ",
        ):
            self.assertEqual(parse_context(text, "album"), f"spotify:album:{ID}")

    def test_another_kind_and_nonsense_are_refused(self):
        for text in (f"spotify:track:{ID}", f"https://open.spotify.com/playlist/{ID}", "https://example.org/album/x", ""):
            self.assertIsNone(parse_context(text, "album"))

    def test_offsets(self):
        self.assertEqual([parse_offset(text) for text in ("0:30", "12:05", "45")], [30, 725, 45])
        self.assertEqual([parse_offset(text) for text in ("1:75", "-3", "bald")], [None] * 3)


class Privacy(unittest.TestCase):
    def test_soloists_messages_lose_what_is_private(self):
        text = redact(
            "logged in as someone.else\n"
            'playing spotify:track:1 "Title" by "Artist"\n'
            "ready, device_id=0d1841b0-976b-4e2a-8a31-0dd74c0f3df3\n"
            "key AAAABBBBCCCCDDDDEEEEFFFF1234 refused\n"
            "Spotify authentication returned session_access_denied."
        )
        for private in ("someone", "Title", "0d1841b0", "AAAABBBB"):
            self.assertNotIn(private, text)
        self.assertIn("session_access_denied", text)

    def test_recorded_events_keep_their_shape_but_not_the_titles(self):
        def event(track: str) -> dict:
            return {
                "type": "track_changed",
                "item": {
                    "uri": f"spotify:track:{track}",
                    "entity_type": "track",
                    "decorations": {
                        "identity": {"name": "Title"},
                        "visual_identity": {"cover": [{"url": "https://i.scdn.co/image/x", "size": "large"}]},
                        "playback": {"duration_ms": 210000},
                    },
                },
            }

        anonymiser = Anonymiser()
        first, second, again = (anonymiser(event(track)) for track in ("one", "two", "one"))
        self.assertEqual(first, again)
        self.assertNotEqual(first["item"]["uri"], second["item"]["uri"])
        self.assertEqual(first["item"]["decorations"]["playback"], {"duration_ms": 210000})
        self.assertNotRegex(json.dumps(first), "Title|scdn|:one")


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *_):
        return None


def visit(url: str) -> str:
    """The browser of the Parent: the address Spotify sends them back to."""
    try:
        urllib.request.build_opener(NoRedirect).open(url)
    except urllib.error.HTTPError as answer:
        return answer.headers["Location"]
    raise AssertionError("no redirect")


class SpotifyWebApi(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.store = Path(directory.name) / "web-api.json"
        self.spotify = SimulatedWebApi(Path(directory.name))
        self.addCleanup(self.spotify.close)

    def api(self) -> WebApi:
        return WebApi(self.store, accounts=self.spotify.url, api=self.spotify.url + "/v1")

    def authorised(self) -> WebApi:
        api = self.api()
        login = api.begin("c" * 32)
        api.finish(login, visit(login.url))
        return api

    def test_authorising_keeps_the_tokens_private_and_for_the_next_run(self):
        self.authorised()
        self.assertEqual(stat.S_IMODE(self.store.stat().st_mode), 0o600)
        self.assertEqual(self.api().account_name(), "Simuliertes Kind")

    def test_a_foreign_or_refused_answer_is_not_accepted(self):
        api = self.api()
        login = api.begin("c" * 32)
        for address in (
            "http://127.0.0.1:8888/callback?code=x&state=other",
            f"http://127.0.0.1:8888/callback?error=access_denied&state={login.state}",
            "nothing",
        ):
            with self.assertRaises(NotAuthorised):
                api.finish(login, address)
        self.assertFalse(self.store.exists())

    def test_expired_tokens_are_renewed_and_stored(self):
        self.spotify.token_lifetime_s = 0
        api = self.authorised()
        api.account_name()
        self.api().account_name()
        self.assertEqual(self.spotify.refreshes, 2)

    def test_the_tracks_of_every_kind_of_context(self):
        api = self.authorised()
        for context in (PLAYLIST, ALBUM, SHOW):
            track, total = api.track(context, 1)
            self.assertEqual((track["uri"], total), (LIBRARY[context][1].uri, len(LIBRARY[context])))

    def test_a_hidden_playlist_has_no_known_tracks(self):
        self.spotify.hidden_contexts = (PLAYLIST,)
        self.assertEqual(self.authorised().track(PLAYLIST, 1), (None, None))


class Reporting(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.store = Path(directory.name) / "results.json"

    def report(self, **statuses) -> str:
        report = Report(self.store)
        for name, status in statuses.items():
            report.add(name, Result(status, ["Einzelheit"]))
        return Report(self.store).text(["Soloist 0"], rehearsal=False)

    ALL = ("kopplung", "start", "uebergang", "weiter", "ereignisse", "dauer")

    def test_all_passed(self):
        self.assertIn("ERGEBNIS: BESTANDEN", self.report(**dict.fromkeys(self.ALL, PASS)))

    def test_a_trial_run_is_no_pass(self):
        text = self.report(**dict.fromkeys(self.ALL, PASS) | {"dauer": TRIAL})
        self.assertIn("ERGEBNIS: NOCH NICHT VOLLSTÄNDIG", text)

    def test_a_missing_or_unclear_test_is_no_pass(self):
        self.assertIn("NOCH NICHT VOLLSTÄNDIG", self.report(kopplung=PASS))
        self.assertIn("NOCH NICHT VOLLSTÄNDIG", self.report(**dict.fromkeys(self.ALL, PASS) | {"weiter": UNCLEAR}))

    def test_a_failure_decides_and_a_repeated_test_replaces_the_old_result(self):
        self.assertIn("ERGEBNIS: NICHT BESTANDEN", self.report(kopplung=PASS, weiter=FAIL))
        self.assertNotIn("NICHT BESTANDEN", self.report(weiter=PASS))
