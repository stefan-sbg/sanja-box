"""The simulated Soloist behind the real one's command line.

Its Behaviour comes from the JSON file named by SIMULATED_SOLOIST, if set.
"""

import argparse
import asyncio
import json
import os
import signal
import sys
from pathlib import Path

from . import Behaviour, PulseSound, SilentClock, SimulatedSoloist

VERSION = "soloist 0.0.0 build 0 (simulated) (linux/any)"


def behaviour() -> Behaviour:
    path = os.environ.get("SIMULATED_SOLOIST")
    return Behaviour(**json.loads(Path(path).read_text())) if path else Behaviour()


def setup_api_key(data_dir: Path) -> int:
    key = sys.stdin.readline().strip()
    if not key or not key.isascii() or not key.isprintable() or " " in key:
        print("invalid API key", file=sys.stderr)
        return 1
    data_dir.mkdir(parents=True, exist_ok=True)
    (data_dir / "api-key").write_text(key)
    return 0


async def pair(data_dir: Path, name: str, how: Behaviour, verbose: bool) -> int:
    if verbose:  # nobody knows what the real one tells here
        print(f"using key {(data_dir / 'api-key').read_text()}", flush=True)
    print(f'waiting for login — connect to "{name}" from your Spotify app', flush=True)
    (data_dir / "session").unlink(missing_ok=True)
    await asyncio.sleep(how.pairing_s)
    if how.pairing == "ok":
        print("logged in as simulated-user", flush=True)
        (data_dir / "session").write_text("paired")
        return 0
    if how.pairing == "denied":
        print("Spotify authentication returned session_access_denied.", flush=True)
    await asyncio.Event().wait()
    return 1


async def daemon(options, how: Behaviour) -> int:
    sound = PulseSound() if os.environ.get("PULSE_SERVER") else SilentClock()
    soloist = SimulatedSoloist(options.device_name, sound, how)
    soloist.logged_in = (options.data_dir / "session").exists() and how.keeps_login
    host, _, port = options.ws.rpartition(":")
    await soloist.serve(host, int(port))
    files = {"ws.addr": host, "ws.port": str(soloist.port)}
    for file, content in files.items():
        (options.data_dir / file).write_text(content)
    if soloist.logged_in:
        print("logged in as simulated-user", flush=True)
    stopped = asyncio.Event()
    for signum in (signal.SIGINT, signal.SIGTERM):
        asyncio.get_running_loop().add_signal_handler(signum, stopped.set)
    await stopped.wait()
    for file in files:
        (options.data_dir / file).unlink(missing_ok=True)
    # A write may wait for a reader that is gone; the process ends regardless.
    os._exit(0)


def main() -> int:
    how = behaviour()
    parser = argparse.ArgumentParser(prog="soloist")
    parser.add_argument("-V", "--version", action="store_true")
    parser.add_argument("-n", "--device-name")
    parser.add_argument("-D", "--data-dir", type=Path, default=Path.home() / ".local/share/soloist")
    parser.add_argument("-C", "--cache-dir", type=Path)
    parser.add_argument("-z", "--cache-size", type=int)
    parser.add_argument("-w", "--ws")
    parser.add_argument("-i", "--initial-volume", type=int, default=40)
    parser.add_argument("--volume-passthrough", action="store_true")
    parser.add_argument("-v", "--verbose", action="store_true")
    parser.add_argument("-p", "--pair", action="store_true")
    parser.add_argument("command", nargs="?", choices=["setup-api-key"])
    options = parser.parse_args()
    if options.version:
        print(VERSION)
        return 0
    if options.command == "setup-api-key":
        return setup_api_key(options.data_dir)
    if how.expired:
        print("this build has expired", file=sys.stderr)
        return 10
    if not options.device_name or not (options.data_dir / "api-key").exists():
        print("device name and API key are required", file=sys.stderr)
        return 1
    if options.pair:
        return asyncio.run(pair(options.data_dir, options.device_name, how, options.verbose))
    return asyncio.run(daemon(options, how))


if __name__ == "__main__":
    sys.exit(main())
