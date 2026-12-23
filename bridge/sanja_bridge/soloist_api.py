"""One question to a running Soloist: is it logged in?

Its WebSocket API greets every connection with auth_state.
"""

import json
import time

from websockets.exceptions import WebSocketException
from websockets.sync.client import connect


def logged_in(port: int, timeout_s: float) -> bool | None:
    """None if nothing on this port answers like Soloist."""
    deadline = time.monotonic() + timeout_s
    try:
        with connect(f"ws://127.0.0.1:{port}", open_timeout=timeout_s, close_timeout=0.2, proxy=None) as connection:
            while (left_s := deadline - time.monotonic()) > 0:
                message = json.loads(connection.recv(left_s))
                if isinstance(message, dict) and message.get("type") == "auth_state":
                    state = message.get("logged_in")
                    return state if isinstance(state, bool) else None
    except (OSError, ValueError, WebSocketException):  # also TimeoutError
        pass
    return None
