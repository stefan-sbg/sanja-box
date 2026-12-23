#!/usr/bin/python3
"""Stands in for Soloist in the installation test: its command line and exit codes, no Spotify.

It follows Spotify's published command line. Files in the data directory that
start with "test-" tell it what to do or what it did.
"""

import argparse
import json
import os
import signal
import socket
import sys
import time
from pathlib import Path

VERSION = "stand-in 1"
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
        print(VERSION)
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
    signal.pause()
    api.close()
    return 0


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    sys.exit(main())
