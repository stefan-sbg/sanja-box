"""The format of the link between the box and the Spotify Bridge (docs/bridge-link.md)."""

import asyncio
import hashlib
import hmac
import json
import struct
from typing import NamedTuple

MAGIC = b"SNJB"
VERSION = 1

# Frame types.
HELLO = 0x01
CHALLENGE = 0x02
PROOF = 0x03
WELCOME = 0x04
REFUSED = 0x05
HEARTBEAT = 0x10
CONTROL = 0x11
SOUND = 0x20
MARKER = 0x21
CREDIT = 0x22

# Why the bridge refuses a connection.
UNKNOWN_VERSION = 1
WRONG_CODE = 2
TOO_MANY_ATTEMPTS = 3

NONCE_BYTES = 32
MAX_HANDSHAKE_PAYLOAD = 256  # from a peer that has not proved anything yet
MAX_PAYLOAD = 4096

_HEADER = struct.Struct(">BBHI")  # type, flags, payload length, stream number


class LinkError(Exception):
    """The peer does not follow the format."""


class Frame(NamedTuple):
    type: int
    stream: int
    payload: bytes


def frame(type: int, payload: bytes = b"", stream: int = 0) -> bytes:
    return _HEADER.pack(type, 0, len(payload), stream) + payload


async def read_frame(reader: asyncio.StreamReader, max_payload: int) -> Frame:
    type, _flags, length, stream = _HEADER.unpack(await reader.readexactly(_HEADER.size))
    if length > max_payload:
        raise LinkError(f"frame of {length} bytes, at most {max_payload} allowed")
    return Frame(type, stream, await reader.readexactly(length))


def hello(nonce: bytes) -> bytes:
    return frame(HELLO, MAGIC + bytes([VERSION]) + nonce)


def challenge(nonce: bytes) -> bytes:
    return frame(CHALLENGE, MAGIC + bytes([VERSION]) + nonce)


def refused(reason: int, retry_after_s: int = 0) -> bytes:
    return frame(REFUSED, MAGIC + struct.pack(">BBH", VERSION, reason, retry_after_s))


def version_of(payload: bytes) -> int:
    """The version in a HELLO or CHALLENGE; its place is the same in every version."""
    if len(payload) <= len(MAGIC) or not payload.startswith(MAGIC):
        raise LinkError("not a Sanja Box link")
    return payload[len(MAGIC)]


def nonce_of(payload: bytes) -> bytes:
    nonce = payload[len(MAGIC) + 1 :]
    if len(nonce) != NONCE_BYTES:
        raise LinkError(f"nonce of {len(nonce)} bytes")
    return nonce


def box_proof(code: str, box_nonce: bytes, bridge_nonce: bytes) -> bytes:
    return _proof(b"sanja-bridge-link box", code, box_nonce, bridge_nonce)


def bridge_proof(code: str, box_nonce: bytes, bridge_nonce: bytes) -> bytes:
    return _proof(b"sanja-bridge-link bridge", code, box_nonce, bridge_nonce)


def _proof(label: bytes, code: str, box_nonce: bytes, bridge_nonce: bytes) -> bytes:
    # The label differs per side, so neither can answer with the other's proof.
    message = label + bytes([VERSION]) + box_nonce + bridge_nonce
    return hmac.new(code.encode("ascii"), message, hashlib.sha256).digest()


def control(message: dict, stream: int = 0) -> bytes:
    return frame(CONTROL, _json(message), stream)


def spotify_state(logged_in: bool, soloist_days_left: int | None) -> bytes:
    """soloist_days_left: None while unknown."""
    days = {} if soloist_days_left is None else {"soloistDaysLeft": soloist_days_left}
    return control({"type": "spotify", "loggedIn": logged_in} | days)


def lost(stream: int, taken_over: bool) -> bytes:
    return control({"type": "lost"} | ({"reason": "takeover"} if taken_over else {}), stream)


def track_marker(stream: int, index: int, offset_ms: int, duration_ms: int) -> bytes:
    message = {"type": "track", "index": index, "offsetMs": offset_ms, "durationMs": duration_ms}
    return frame(MARKER, _json(message), stream)


def end_marker(stream: int) -> bytes:
    return frame(MARKER, _json({"type": "end"}), stream)


def _json(message: dict) -> bytes:
    return json.dumps(message, separators=(",", ":")).encode()


def credit_bytes(payload: bytes) -> int:
    """How many more bytes of sound the box takes, from a CREDIT frame."""
    if len(payload) != 4:
        raise LinkError(f"credit of {len(payload)} bytes")
    return int.from_bytes(payload)


def control_message(payload: bytes) -> dict:
    """The message in a CONTROL frame; empty if it is JSON but not an object."""
    try:
        message = json.loads(payload)
    except (ValueError, RecursionError) as error:
        raise LinkError(f"malformed control message: {error}") from error
    return message if isinstance(message, dict) else {}
