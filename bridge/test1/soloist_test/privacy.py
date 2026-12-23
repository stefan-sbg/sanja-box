"""Keeps names, titles, keys and tokens out of everything that is written."""

import json
import os
import re
from pathlib import Path

_UUID = re.compile(r"\b[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}\b", re.IGNORECASE)
_TOKEN = re.compile(r"[A-Za-z0-9_\-+/=]{24,}")
_LOGIN = re.compile(r"(logged in as ).*")


def redact(text: str, secret: str = "") -> str:
    """Soloist's own messages without account, titles, ids and keys."""
    if secret:
        text = text.replace(secret, "<entfernt>")
    lines = []
    for line in text.splitlines():
        if "spotify:" in line:
            continue  # what is playing, with title and artist
        line = _LOGIN.sub(r"\1<Konto>", line)
        lines.append(_TOKEN.sub(lambda m: m[0] if _is_word(m[0]) else "<entfernt>", _UUID.sub("<Kennung>", line)))
    return "\n".join(lines)


def _is_word(text: str) -> bool:
    """session_access_denied and the like are what we want to see."""
    return bool(re.fullmatch(r"[a-z]+(?:[_-][a-z]+)+", text))


class Anonymiser:
    """Soloist's events with their shape, but without what a family listens to.

    The same URI always gets the same replacement, so changes stay visible.
    """

    def __init__(self):
        self._aliases: dict[str, str] = {}

    def __call__(self, value, key: str = ""):
        if isinstance(value, dict):
            return {name: self(inner, name) for name, inner in value.items() if name != "visual_identity"}
        if isinstance(value, list):
            return [self(inner, key) for inner in value]
        if isinstance(value, str) and value:
            if key in ("uri", "uid"):
                return self._alias(value)
            if key == "name":
                return "<Name>"
        return value

    def _alias(self, identifier: str) -> str:
        if identifier not in self._aliases:
            head = ":".join(identifier.split(":")[:2]) if identifier.startswith("spotify:") else "uid"
            self._aliases[identifier] = f"{head}:{len(self._aliases) + 1}"
        return self._aliases[identifier]


def write_private(path: Path, content: str) -> None:
    """Replaces the file; at no time can others read it."""
    fresh = path.with_name(path.name + ".new")
    fresh.unlink(missing_ok=True)
    with os.fdopen(os.open(fresh, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w") as file:
        file.write(content)
    fresh.replace(path)


def read_json(path: Path, default):
    try:
        return json.loads(path.read_text())
    except (OSError, ValueError):
        return default
