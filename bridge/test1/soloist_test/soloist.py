"""Soloist itself: download, start, and what it says over its WebSocket API."""

import io
import json
import os
import shutil
import subprocess
import tarfile
import threading
import time
import urllib.request
from collections.abc import Callable
from pathlib import Path

from . import processes
from .privacy import redact
from .spotify import DEVICE_NAME

DOWNLOAD = "https://soloist-builds.spotifycdn.com"
ARCHIVE = "soloist_release_arm64.tar.gz"
EXPIRED = 10


class SoloistGone(Exception):
    """Soloist is not (or no longer) running; the text says why, in German."""


def _gone(code: int | None) -> SoloistGone:
    if code == EXPIRED:
        return SoloistGone("Diese Soloist-Version ist abgelaufen. Beim nächsten Start wird sie neu geladen.")
    return SoloistGone(f"Soloist hat sich beendet (Code {code}).")


class Installation:
    """Where Soloist and its data live: all of it below the test's directory."""

    def __init__(self, state: Path):
        self.program = state / "bin/soloist"
        self.data = state / "soloist-data"
        self.cache = state / "soloist-cache"
        self.log = state / "soloist.log"
        # Both go when the data directory goes.
        self._key_saved = self.data / "key-saved-by-test1"
        self._paired = self.data / "paired-by-test1"
        self._key = ""  # only in the run it was entered in, to keep it out of the log

    def download(self, source: str) -> None:
        with urllib.request.urlopen(f"{source}/{ARCHIVE}", timeout=60) as answer:
            packed = answer.read()
        # Only the program is taken out; paths in the archive have no say.
        with tarfile.open(fileobj=io.BytesIO(packed), mode="r:gz") as archive:
            member = next((entry for entry in archive if Path(entry.name).name == "soloist" and entry.isfile()), None)
            if member is None:
                raise SoloistGone("Im Download steckt kein Soloist.")
            content = archive.extractfile(member).read()
        self.program.parent.mkdir(exist_ok=True)
        fresh = self.program.with_name("soloist.new")
        fresh.write_bytes(content)
        fresh.chmod(0o755)
        fresh.replace(self.program)

    def version(self) -> str | None:
        """None if there is no Soloist that starts."""
        try:
            shown = subprocess.run([self.program, "--version"], capture_output=True, text=True, timeout=20)
        except (OSError, subprocess.TimeoutExpired):
            return None
        return shown.stdout.strip().splitlines()[0] if shown.returncode == 0 and shown.stdout.strip() else None

    @property
    def has_key(self) -> bool:
        return self._key_saved.exists()

    @property
    def paired(self) -> bool:
        return self._paired.exists()

    @paired.setter
    def paired(self, paired: bool) -> None:
        if paired:
            self._paired.touch()
        else:
            self._paired.unlink(missing_ok=True)

    def save_key(self, key: str) -> bool:
        """Hands the key over on standard input, where no process list shows it."""
        self.data.mkdir(exist_ok=True)
        self._key = key
        saved = subprocess.run(
            [self.program, "setup-api-key", "--data-dir", self.data], input=key + "\n", capture_output=True, text=True
        )
        if saved.returncode == 0:
            self._key_saved.touch()
        return saved.returncode == 0

    def start(self, environment: dict[str, str], *options: str) -> "Process":
        command = [
            str(self.program), "--device-name", DEVICE_NAME, "--data-dir", str(self.data),
            "--cache-dir", str(self.cache), "--cache-size", "200", *options,
        ]  # fmt: skip
        return Process(command, environment, self.log, self._key)

    def forget_login(self) -> None:
        shutil.rmtree(self.data, ignore_errors=True)
        self.log.unlink(missing_ok=True)

    def remove(self) -> None:
        self.forget_login()
        self.drop_cache()
        shutil.rmtree(self.program.parent, ignore_errors=True)

    def drop_cache(self) -> None:
        shutil.rmtree(self.cache, ignore_errors=True)


class Process:
    """A running Soloist. Its messages are kept without private details."""

    def __init__(self, command: list[str], environment: dict[str, str], log: Path, key: str):
        self.messages: list[str] = []
        self._log = log
        self._key = key
        self._process = processes.start(
            command, env={**os.environ, **environment}, stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
        )  # fmt: skip
        self._reader = threading.Thread(target=self._read, daemon=True)
        self._reader.start()

    def _read(self) -> None:
        with open(self._log, "a") as log:
            for line in self._process.stdout:
                if line := redact(line, self._key):
                    self.messages.append(line)
                    log.write(f"{time.strftime('%H:%M:%S')} {line}\n")
                    log.flush()

    def exit_code(self) -> int | None:
        code = self._process.poll()
        if code is not None:
            self._reader.join(2)
        return code

    def stop(self) -> None:
        processes.end(self._process)


class Client:
    """Listens to Soloist and keeps every event with the time it came."""

    def __init__(self, installation: Installation, process: Process, timeout: float = 30):
        from websockets.exceptions import WebSocketException  # installed by this script
        from websockets.sync.client import connect

        self.events: list[tuple[float, dict]] = []
        # For judging the sound: (time, "track" | "status" | "restart", status)
        self.timeline: list[tuple[float, str, str]] = []
        self.logged_in = False
        self.is_active = False
        self.inactive_since: float | None = None
        self.status = "idle"
        self.item: dict = {}
        self.context = ""
        self.source = "context"  # where the current Track comes from
        self.upcoming: list[dict] = []
        self._process = process
        self._changed = threading.Condition()
        self._closed = False
        port_file = installation.data / "ws.port"
        deadline = time.monotonic() + timeout
        while True:
            if (code := process.exit_code()) is not None:
                raise _gone(code)
            try:
                self._socket = connect(f"ws://127.0.0.1:{int(port_file.read_text())}", open_timeout=5, max_size=2**24)
                break
            except (OSError, ValueError, WebSocketException):
                if time.monotonic() > deadline:
                    raise SoloistGone("Soloist läuft, aber seine Schnittstelle antwortet nicht.") from None
                time.sleep(0.1)
        threading.Thread(target=self._listen, daemon=True).start()

    def _listen(self) -> None:
        try:
            for text in self._socket:
                event = json.loads(text)
                with self._changed:
                    self._take(time.monotonic(), event)
                    self._changed.notify_all()
        except Exception:  # whatever ends the connection ends the listening
            pass
        with self._changed:
            self._closed = True
            self._changed.notify_all()

    def _take(self, now: float, event: dict) -> None:
        self.events.append((now, event))
        if "logged_in" in event:
            self.logged_in = event["logged_in"]
        if "is_active" in event:
            if self.is_active and not event["is_active"]:
                self.inactive_since = now
            self.is_active = event["is_active"]
            if self.is_active:
                self.inactive_since = None
        kind = event.get("type")
        if kind == "queue_changed":
            self.upcoming = event.get("upcoming", [])
        elif kind == "context_changed":
            self.context = event["context"].get("uri", "")
        elif kind == "track_changed":
            self._set_item(event["item"])
            self.timeline.append((now, "track", ""))
        elif kind == "playback_state":
            self.context = event.get("context", {}).get("uri", "") or self.context
            if event.get("item", {}).get("uri"):
                if event["item"]["uri"] != self.item.get("uri"):
                    self._set_item(event["item"])
                self.item = event["item"]
        if kind in ("playback_changed", "playback_state") and event.get("status", self.status) != self.status:
            self.status = event["status"]
            self.timeline.append((now, "status", self.status))

    def _set_item(self, item: dict) -> None:
        uri = item.get("uri")
        queued = next((entry for entry in self.upcoming if entry.get("item", {}).get("uri") == uri), None)
        self.source = queued.get("source", "context") if queued else "context"
        self.item = item

    def send(self, command: str, **fields) -> None:
        from websockets.exceptions import ConnectionClosed

        try:
            self._socket.send(json.dumps({"type": "command", "command": command, **fields}))
        except ConnectionClosed:
            raise _gone(self._process.exit_code()) from None

    def wait(self, met: Callable[[], object], timeout: float):
        """The first true answer of `met`, or None after the timeout."""
        deadline = time.monotonic() + timeout
        with self._changed:
            while not (answer := met()):
                if self._closed:
                    raise _gone(self._process.exit_code())
                left = deadline - time.monotonic()
                if left <= 0:
                    return None
                self._changed.wait(min(left, 0.5))
            return answer

    def first(self, kind: str, since: float, **fields) -> tuple[float, dict] | None:
        for at, event in self.events:
            if at >= since and event.get("type") == kind and all(
                event.get(key) == value for key, value in fields.items()
            ):
                return at, event
        return None

    def playing_since(self, at: float) -> float | None:
        """When Soloist first said after `at` that it plays."""
        for when, event in self.events:
            if when >= at and event.get("status") == "playing":
                return when
        return None

    def note_restart(self, at: float) -> None:
        """The script itself starts something; what follows is not Soloist's doing."""
        with self._changed:
            self.timeline.append((at, "restart", ""))
            self.timeline.sort(key=lambda entry: entry[0])

    def close(self) -> None:
        self._socket.close()
