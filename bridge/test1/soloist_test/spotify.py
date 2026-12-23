"""Spotify's Web API, as the box uses it: PKCE login and starting a Context."""

import base64
import hashlib
import json
import secrets
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass
from pathlib import Path

from .privacy import read_json, write_private

ACCOUNTS = "https://accounts.spotify.com"
API = "https://api.spotify.com/v1"
REDIRECT_URI = "http://127.0.0.1:8888/callback"
# The same as the box asks for (components/box_core/src/spotify_connection.cpp).
SCOPES = "user-read-playback-state user-modify-playback-state playlist-read-private playlist-read-collaborative"
DEVICE_NAME = "Sanja Box"
_LISTS = {"playlist": "playlists/{}/items", "album": "albums/{}/tracks", "show": "shows/{}/episodes"}


class NotAuthorised(Exception):
    """There is no valid login; the text says why, in German."""


class ApiError(Exception):
    def __init__(self, status: int, message: str):
        super().__init__(f"Spotify antwortet mit {status}: {message}" if status else message)
        self.status = status


@dataclass(frozen=True)
class Login:
    url: str
    client_id: str
    verifier: str
    state: str


class WebApi:
    def __init__(self, store: Path, accounts: str = ACCOUNTS, api: str = API):
        self._store = store
        self._accounts = accounts
        self._api = api
        self._tokens: dict = read_json(store, {})

    @property
    def authorised(self) -> bool:
        return "refresh_token" in self._tokens

    def forget(self) -> None:
        self._tokens = {}

    def begin(self, client_id: str) -> Login:
        verifier = secrets.token_urlsafe(64)
        challenge = base64.urlsafe_b64encode(hashlib.sha256(verifier.encode()).digest()).rstrip(b"=").decode()
        state = secrets.token_urlsafe(16)
        query = urllib.parse.urlencode(
            {
                "client_id": client_id,
                "response_type": "code",
                "redirect_uri": REDIRECT_URI,
                "scope": SCOPES,
                "code_challenge_method": "S256",
                "code_challenge": challenge,
                "state": state,
                "show_dialog": "true",
            }
        )
        return Login(f"{self._accounts}/authorize?{query}", client_id, verifier, state)

    def finish(self, login: Login, address: str) -> None:
        answer = dict(urllib.parse.parse_qsl(urllib.parse.urlsplit(address.strip()).query))
        if "code" not in answer and "error" not in answer:
            raise NotAuthorised("In dieser Adresse steht keine Antwort von Spotify.")
        if answer.get("state") != login.state:
            raise NotAuthorised("Die Adresse gehört zu einem anderen Versuch.")
        if "error" in answer:
            raise NotAuthorised("Der Zugriff wurde bei Spotify abgelehnt.")
        self._grant(
            login.client_id,
            grant_type="authorization_code",
            code=answer["code"],
            redirect_uri=REDIRECT_URI,
            code_verifier=login.verifier,
        )

    def _grant(self, client_id: str, **form: str) -> None:
        body = urllib.parse.urlencode({"client_id": client_id, **form}).encode()
        request = urllib.request.Request(f"{self._accounts}/api/token", body, method="POST")
        try:
            granted = _send(request)
        except ApiError as error:
            if error.status in (400, 401):
                raise NotAuthorised("Spotify nimmt die Anmeldung nicht an (Client ID, Redirect URI?).") from None
            raise
        self._tokens = {
            "client_id": client_id,
            "access_token": granted["access_token"],
            # Spotify may keep the old refresh token and then sends none.
            "refresh_token": granted.get("refresh_token") or self._tokens.get("refresh_token"),
            "expires_at": time.time() + granted.get("expires_in", 3600),
        }
        write_private(self._store, json.dumps(self._tokens))

    def _call(self, method: str, path: str, body: dict | None = None):
        if not self.authorised:
            raise NotAuthorised("Die Anmeldung für die Web API fehlt.")
        if time.time() > self._tokens["expires_at"] - 60:
            self._grant(
                self._tokens["client_id"], grant_type="refresh_token", refresh_token=self._tokens["refresh_token"]
            )
        request = urllib.request.Request(
            f"{self._api}{path}", b"" if body is None and method == "PUT" else body and json.dumps(body).encode(),
            {"Authorization": f"Bearer {self._tokens['access_token']}", "Content-Type": "application/json"},
            method=method,
        )  # fmt: skip
        return _send(request)

    def account_name(self) -> str:
        profile = self._call("GET", "/me")
        return profile.get("display_name") or profile["id"]

    def device(self, attempts: int = 10) -> str | None:
        """The id of "Sanja Box", looked up by its name like the box does."""
        for attempt in range(attempts):
            if attempt:
                time.sleep(1)
            for device in self._call("GET", "/me/player/devices").get("devices", []):
                if device.get("name") == DEVICE_NAME and device.get("id"):
                    return device["id"]
        return None

    def play(self, device: str, context: str, index: int, position_ms: int) -> None:
        query = f"device_id={urllib.parse.quote(device)}"
        body = {"context_uri": context, "offset": {"position": index}, "position_ms": position_ms}
        self._call("PUT", f"/me/player/play?{query}", body)
        # Like on the box: a failure here is no reason to fail the start.
        for path in ("shuffle?state=false", "repeat?state=off"):
            try:
                self._call("PUT", f"/me/player/{path}&{query}")
            except ApiError:
                pass

    def track(self, context: str, index: int) -> tuple[dict | None, int | None]:
        """The Track at that place and how many there are, None where Spotify does not say."""
        _, kind, identifier = context.split(":")
        try:
            page = self._call("GET", f"/{_LISTS[kind].format(identifier)}?limit=1&offset={index}")
        except ApiError as error:
            if error.status in (403, 404):
                return None, None  # not the account's own playlist
            raise
        items = page.get("items") or [None]
        entry = items[0] or {}
        track = (entry.get("item") or entry.get("track")) if kind == "playlist" else entry
        return track or None, page.get("total")


def _send(request: urllib.request.Request):
    try:
        with urllib.request.urlopen(request, timeout=20) as answer:
            body = answer.read()
    except urllib.error.HTTPError as error:
        raise ApiError(error.code, _message(error.read())) from None
    except OSError as error:
        raise ApiError(0, f"Spotify ist nicht erreichbar ({getattr(error, 'reason', error)}).") from None
    try:
        return json.loads(body) if body else {}
    except ValueError:
        return {}  # some player calls answer with something else than JSON


def _message(body: bytes) -> str:
    try:
        error = json.loads(body)["error"]
        return error["message"] if isinstance(error, dict) else str(error)
    except (ValueError, KeyError, TypeError):
        return "ohne Erklärung"
