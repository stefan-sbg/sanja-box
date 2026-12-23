"""Command line of the Spotify Bridge: python3 -m sanja_bridge serve | code"""

import argparse
import asyncio
import logging
import os
import signal
import sys
from pathlib import Path

from . import pairing_code, playing, soloist_expiry
from .announcement import announce
from .service import Service

DEFAULT_PORT = 24725
LOOK_AT_SOLOIST_EVERY_S = 60


def default_state_dir() -> Path:
    # systemd sets STATE_DIRECTORY for a unit with StateDirectory=.
    if directory := os.environ.get("STATE_DIRECTORY"):
        return Path(directory)
    return Path(os.environ.get("XDG_STATE_HOME") or Path.home() / ".local/state") / "sanja-bridge"


async def watch_soloist(builds: Path, service: Service) -> None:
    """The build changes with an update, and its days pass."""
    while True:
        service.set_soloist_days_left(soloist_expiry.installed_days_left(builds))
        await asyncio.sleep(LOOK_AT_SOLOIST_EVERY_S)


async def serve(code: str, host: str, port: int, builds: Path | None, playing_socket: Path | None) -> None:
    stopped = asyncio.Event()
    loop = asyncio.get_running_loop()
    for signum in (signal.SIGINT, signal.SIGTERM):
        loop.add_signal_handler(signum, stopped.set)
    service = Service(code)
    await service.start(host, port)
    logging.info("waiting for the box on port %s", service.port)
    tasks = [asyncio.create_task(announce(service.port))]
    if builds:
        tasks.append(asyncio.create_task(watch_soloist(builds, service)))
    answering = await playing.answer(playing_socket, service.playing) if playing_socket else None
    await stopped.wait()
    for task in tasks:
        task.cancel()
    await asyncio.gather(*tasks, return_exceptions=True)
    if answering:
        answering.close()
    await service.stop()


def main() -> None:
    parser = argparse.ArgumentParser(prog="sanja_bridge", description="The Spotify Bridge of the Sanja Box")
    parser.add_argument("--state-dir", type=Path, help="where the Pairing Code is kept")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("code", help="show the Pairing Code to enter in the Web App")
    serving = commands.add_parser("serve", help="run the bridge")
    # IPv4 only: an IPv6 address may be reachable from the internet.
    serving.add_argument("--host", default="0.0.0.0", help="address to listen on (default: all IPv4 addresses)")
    serving.add_argument("--port", type=int, default=DEFAULT_PORT, help="default: %(default)s; 0 picks a free one")
    serving.add_argument("--soloist", type=Path, help="where the builds of Soloist are, to tell when it expires")
    serving.add_argument("--playing-socket", type=Path, help="where to answer whether something plays")
    arguments = parser.parse_args()

    try:
        code, created = pairing_code.load_or_create(arguments.state_dir or default_state_dir())
    except (OSError, pairing_code.DamagedCode) as error:
        sys.exit(f"no Pairing Code: {error}")

    if arguments.command == "code":
        print(pairing_code.for_people(code))
        return

    # The journal knows the time itself.
    time = "" if "JOURNAL_STREAM" in os.environ else "%(asctime)s "
    logging.basicConfig(level=logging.INFO, format=f"{time}%(levelname)s %(message)s")
    # Only on a terminal: under systemd the output ends up in the journal.
    if created and sys.stdout.isatty():
        print(f"Pairing Code for the Web App: {pairing_code.for_people(code)}")
    else:
        logging.info("run 'python3 -m sanja_bridge code' to see the Pairing Code")
    try:
        asyncio.run(serve(code, arguments.host, arguments.port, arguments.soloist, arguments.playing_socket))
    except OSError as error:
        sys.exit(f"cannot serve: {error}")


if __name__ == "__main__":
    main()
