"""One question to a running Soloist: is it logged in?

Its WebSocket API greets every connection with auth_state, so this needs only
the opening handshake (RFC 6455) and the first messages.
"""

import base64
import json
import os
import socket
import time
from typing import BinaryIO

TEXT = 1
MAX_MESSAGE = 1 << 20


def logged_in(port: int, timeout_s: float) -> bool | None:
    """None if nothing on this port answers like Soloist."""
    deadline = time.monotonic() + timeout_s
    try:
        with socket.create_connection(("127.0.0.1", port), timeout_s) as connection:
            key = base64.b64encode(os.urandom(16)).decode()
            connection.sendall(
                f"GET / HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode()
            )
            with connection.makefile("rb") as stream:
                if b" 101 " not in stream.readline(1024):
                    return None
                while stream.readline(4096).strip():
                    pass
                while time.monotonic() < deadline:
                    message = _next_message(stream)
                    if isinstance(message, dict) and message.get("type") == "auth_state":
                        state = message.get("logged_in")
                        return state if isinstance(state, bool) else None
    except (OSError, EOFError, ValueError):
        pass
    return None


def _next_message(stream: BinaryIO) -> object:
    """None for what is not text."""
    kind, length = _read(stream, 2)
    length &= 0x7F
    if length >= 126:
        length = int.from_bytes(_read(stream, 2 if length == 126 else 8))
    if length > MAX_MESSAGE:
        raise ValueError("too long")
    payload = _read(stream, length)
    return json.loads(payload) if kind == 0x80 | TEXT else None


def _read(stream: BinaryIO, length: int) -> bytes:
    data = stream.read(length)
    if len(data) < length:
        raise EOFError
    return data
