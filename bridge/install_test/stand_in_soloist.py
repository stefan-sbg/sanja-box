#!/usr/bin/python3
"""Stands in for Soloist in the tests: its command line, exit codes and login state, no Spotify.

It follows Spotify's published command line and WebSocket API, of which it only
knows auth_state. Files in the data directory that start with "test-" tell it
what to do or what it did.
"""

import argparse
import base64
import hashlib
import json
import os
import signal
import socket
import sys
import time
from pathlib import Path

VERSION = "stand-in 1"
BUILT = 0  # seconds since 1970; set by the tests
MDNS = ("0.0.0.0", 5353)


def arguments() -> argparse.Namespace:
    parser = argparse.ArgumentParser()
    parser.add_argument("command", nargs="?", choices=["setup-api-key"])
    parser.add_argument("-n", "--device-name")
    parser.add_argument("-D", "--data-dir", type=Path)
    parser.add_argument("-C", "--cache-dir", type=Path)
    parser.add_argument("-z", "--cache-size", type=int)
    parser.add_argument("-i", "--initial-volume", type=int, default=40)
    parser.add_argument("--volume-passthrough", action="store_true")
    parser.add_argument("-w", "--ws")
    parser.add_argument("-p", "--pair", action="store_true")
    parser.add_argument("-V", "--version", action="store_true")
    return parser.parse_args()


def main() -> int:
    given = arguments()
    if given.version:
        date = time.strftime("%Y%m%d", time.gmtime(BUILT))
        print(f"{VERSION} build {BUILT} ({date}) (gstandin) (linux/test)" if BUILT else VERSION)
        return 0
    data: Path = given.data_dir
    if given.command == "setup-api-key":
        (data / "api-key").write_text(sys.stdin.readline().strip())
        return 0
    if (data / "test-expired").exists():
        return 10
    if not given.device_name or not (data / "api-key").exists():
        print("no device name or API key", file=sys.stderr)
        return 1
    if given.pair:
        # Like the real one it stays invisible while another program has the port.
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as discovery:
            discovery.bind(MDNS)
            (data / "test-pairing").touch()
            while not (data / "test-chosen").exists():
                time.sleep(0.1)
        (data / "test-chosen").unlink()
        (data / "test-pairing").unlink()
        (data / "session").write_text("logged in")
        return 0
    (given.cache_dir / "written").touch()
    host, port = given.ws.rsplit(":", 1)
    api = socket.create_server((host, int(port)))
    started = {**vars(given), "data_dir": str(data), "cache_dir": str(given.cache_dir), "pid": os.getpid()}
    started["environment"] = {name: value for name, value in os.environ.items() if name.startswith("P")}
    draft = data / "test-started.new"
    draft.write_text(json.dumps(started))
    draft.replace(data / "test-started")
    while True:
        connection, _ = api.accept()
        with connection:
            tell_login(connection, (data / "session").exists())


def tell_login(connection: socket.socket, logged_in: bool) -> None:
    """The start of a WebSocket connection, and the message Soloist greets with."""
    connection.settimeout(5)
    try:
        request = connection.makefile("rb")
        key = b""
        while (line := request.readline().strip()) != b"":
            name, _, value = line.partition(b":")
            if name.lower() == b"sec-websocket-key":
                key = value.strip()
        accept = base64.b64encode(hashlib.sha1(key + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest())
        connection.sendall(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                           b"Sec-WebSocket-Accept: " + accept + b"\r\n\r\n")  # fmt: skip
        state = {"type": "auth_state", "logged_in": logged_in, "is_active": False, "device_name": "Sanja Box"}
        message = json.dumps(state).encode()
        connection.sendall(bytes([0x81, len(message)]) + message)
        request.read(1)  # until the other end closes
    except OSError:
        pass


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    sys.exit(main())
