"""Understands what the Spotify app shares and how people write times."""

import re

_CONTEXT = re.compile(
    r"(?:https?://)?open\.spotify\.com/(?:intl-[a-z-]+/)?(\w+)/([A-Za-z0-9]{22})(?:[/?#].*)?"
    r"|spotify:(\w+):([A-Za-z0-9]{22})"
)


def parse_context(text: str, kind: str) -> str | None:
    match = _CONTEXT.fullmatch(text.strip())
    if not match:
        return None
    found, identifier = match[1] or match[3], match[2] or match[4]
    return f"spotify:{kind}:{identifier}" if found == kind else None


def parse_offset(text: str) -> int | None:
    """Seconds from "m:ss" or plain seconds."""
    match = re.fullmatch(r"(?:(\d{1,3}):([0-5]\d)|(\d{1,5}))", text.strip())
    if not match:
        return None
    return int(match[3]) if match[3] else int(match[1]) * 60 + int(match[2])
