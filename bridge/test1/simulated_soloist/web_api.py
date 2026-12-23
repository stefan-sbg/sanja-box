"""The parts of Spotify's login, Web API and download that Test 1 uses.

One HTTP server for all of it. A start reaches the simulated Soloist that runs
with the given data directory.
"""

import base64
import hashlib
import io
import json
import secrets
import tarfile
import threading
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from websockets.sync.client import connect

from .library import LIBRARY

ROOT = Path(__file__).resolve().parents[1]
SCOPES = {
    "user-read-playback-state",
    "user-modify-playback-state",
    "playlist-read-private",
    "playlist-read-collaborative",
}


def soloist_archive() -> bytes:
    """A download like Spotify's: a tar.gz with the executable in it."""
    script = f'#!/bin/sh\nPYTHONPATH={ROOT} exec python3 -m simulated_soloist "$@"\n'.encode()
    packed = io.BytesIO()
    with tarfile.open(fileobj=packed, mode="w:gz") as archive:
        member = tarfile.TarInfo("soloist")
        member.size, member.mode = len(script), 0o755
        archive.addfile(member, io.BytesIO(script))
    return packed.getvalue()


class SimulatedWebApi:
    def __init__(self, data_dir: Path, token_lifetime_s: int = 3600, hidden_contexts: tuple[str, ...] = ()):
        self.data_dir = data_dir
        self.token_lifetime_s = token_lifetime_s
        # Contexts whose Tracks the API does not list, as for foreign playlists
        self.hidden_contexts = hidden_contexts
        self.issued: list[str] = []  # every token and code ever handed out
        self.refreshes = 0
        self._codes: dict[str, dict] = {}
        self._access = ""
        self._refresh = ""
        api = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *_):
                pass

            def _reply(self):
                length = int(self.headers.get("Content-Length") or 0)
                url = urllib.parse.urlsplit(self.path)
                status, headers, body = api._answer(
                    self.command, url.path, dict(urllib.parse.parse_qsl(url.query)),
                    self.rfile.read(length), self.headers.get("Authorization", ""),
                )  # fmt: skip
                self.send_response(status)
                for name, value in headers.items():
                    self.send_header(name, value)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            do_GET = do_PUT = do_POST = _reply

        self._server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.url = f"http://127.0.0.1:{self._server.server_address[1]}"
        threading.Thread(target=self._server.serve_forever, daemon=True).start()

    def close(self) -> None:
        self._server.shutdown()
        self._server.server_close()

    def soloist(self, name: str, **fields) -> bool:
        """Does something to the running Soloist; False if there is none."""
        try:
            port = (self.data_dir / "ws.port").read_text()
            with connect(f"ws://127.0.0.1:{port}") as socket:
                if not json.loads(socket.recv())["logged_in"]:
                    return False
                socket.send(json.dumps({"type": "simulation", "command": name, **fields}))
                while json.loads(socket.recv())["type"] != "simulation_result":
                    pass
            return True
        except OSError:
            return False

    def _token(self) -> str:
        token = secrets.token_urlsafe(32)
        self.issued.append(token)
        return token

    def _answer(self, method: str, path: str, query: dict, body: bytes, authorization: str):
        def reply(status: int, content=None, **headers):
            return status, headers, b"" if content is None else json.dumps(content).encode()

        if path.startswith("/soloist_release_"):
            return 200, {}, soloist_archive()
        if path == "/authorize":
            assert query["response_type"] == "code" and query["code_challenge_method"] == "S256"
            assert set(query["scope"].split()) == SCOPES
            code = self._token()
            self._codes[code] = query
            back = urllib.parse.urlencode({"code": code, "state": query["state"]})
            return reply(302, Location=f"{query['redirect_uri']}?{back}")
        if path == "/api/token":
            return reply(*self._grant(dict(urllib.parse.parse_qsl(body.decode()))))
        if authorization != f"Bearer {self._access}" or not self._access:
            return reply(401, {"error": {"status": 401, "message": "The access token expired"}})
        return reply(*self._api(method, path.removeprefix("/v1"), query, body))

    def _grant(self, form: dict):
        if form["grant_type"] == "authorization_code":
            asked = self._codes.pop(form["code"], None)
            digest = hashlib.sha256(form["code_verifier"].encode()).digest()
            challenge = base64.urlsafe_b64encode(digest).rstrip(b"=").decode()
            valid = asked and all(
                (asked["code_challenge"] == challenge, asked["redirect_uri"] == form["redirect_uri"],
                 asked["client_id"] == form["client_id"])
            )  # fmt: skip
        else:
            valid = form["refresh_token"] == self._refresh
            self.refreshes += 1
        if not valid:
            return 400, {"error": "invalid_grant"}
        self._access, self._refresh = self._token(), self._token()
        return 200, {
            "access_token": self._access,
            "token_type": "Bearer",
            "expires_in": self.token_lifetime_s,
            "refresh_token": self._refresh,
        }

    def _api(self, method: str, path: str, query: dict, body: bytes):
        parts = path.strip("/").split("/")
        if path == "/me":
            return 200, {"display_name": "Simuliertes Kind", "id": "simulated"}
        if path == "/me/player/devices":
            running = (self.data_dir / "ws.port").exists() and (self.data_dir / "session").exists()
            devices = [{"id": "simulated-device", "name": "Sanja Box", "type": "Speaker"}] if running else []
            return 200, {"devices": devices}
        if path == "/me/player/play" and method == "PUT":
            start = json.loads(body)
            context = start["context_uri"]
            index = start["offset"]["position"]
            if context not in LIBRARY or index >= len(LIBRARY[context]):
                return 404, {"error": {"status": 404, "message": "Not found"}}
            started = self.soloist("start", context=context, index=index, position_ms=start["position_ms"])
            return (204, None) if started else (404, {"error": {"status": 404, "message": "Device not found"}})
        if path in ("/me/player/shuffle", "/me/player/repeat") and method == "PUT":
            return 204, None
        if len(parts) == 3 and parts[0] in ("playlists", "albums", "shows"):
            context = f"spotify:{parts[0][:-1]}:{parts[1]}"
            if context not in LIBRARY or context in self.hidden_contexts:
                return 403, {"error": {"status": 403, "message": "Forbidden"}}
            first, limit = int(query.get("offset", 0)), int(query.get("limit", 20))
            tracks = [
                {"uri": track.uri, "name": track.name, "duration_ms": track.duration_ms}
                for track in LIBRARY[context]
            ]
            page = tracks[first : first + limit]
            items = [{"item": track} for track in page] if parts[0] == "playlists" else page
            return 200, {"items": items, "total": len(tracks)}
        return 404, {"error": {"status": 404, "message": "Service not found"}}
