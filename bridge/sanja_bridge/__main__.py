"""Command line of the Spotify Bridge: python3 -m sanja_bridge serve | code"""

import argparse
import asyncio
import logging
import os
import signal
import socket
import sys
from pathlib import Path

from . import pairing_code, playing, soloist_expiry
from .announcement import announce
from .service import Service
from .soloist import Soloist
from .sound_pipe import SoundPipe

DEFAULT_PORT = 24725
PIPE_PATIENCE_S = 10
LOOK_AT_SOLOIST_EVERY_S = 60


def default_state_dir() -> Path:
    # systemd sets STATE_DIRECTORY for a unit with StateDirectory=.
    if directory := os.environ.get("STATE_DIRECTORY"):
        return Path(directory)
    return Path(os.environ.get("XDG_STATE_HOME") or Path.home() / ".local/state") / "sanja-bridge"


def tell_systemd(state: str) -> None:
    """For a unit with Type=notify; without systemd nothing happens."""
    address = os.environ.get("NOTIFY_SOCKET")
    if not address:
        return
    if address.startswith("@"):
        address = "\0" + address[1:]
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as systemd:
        systemd.sendto(state.encode(), address)


async def watch_soloist(builds: Path, service: Service) -> None:
    """The build changes with an update, and its days pass."""
    while True:
        service.set_soloist_days_left(soloist_expiry.installed_days_left(builds))
        await asyncio.sleep(LOOK_AT_SOLOIST_EVERY_S)


async def serve(code: str, options: argparse.Namespace) -> None:
    stopped = asyncio.Event()
    loop = asyncio.get_running_loop()
    for signum in (signal.SIGINT, signal.SIGTERM):
        loop.add_signal_handler(signum, stopped.set)
    pipe = SoundPipe(options.sound) if options.sound else None
    service = Service(code, soloist=Soloist(options.soloist_api) if options.soloist_api else None, pipe=pipe)
    await service.start(options.host, options.port)
    logging.info("waiting for the box on port %s", service.port)
    answering = await playing.answer(options.playing_socket, service.playing) if options.playing_socket else None
    tasks = [asyncio.create_task(announce(service.port)), asyncio.create_task(get_ready(pipe))]
    if options.soloist:
        tasks.append(asyncio.create_task(watch_soloist(options.soloist, service)))
    await stopped.wait()
    for task in tasks:
        task.cancel()
    await asyncio.gather(*tasks, return_exceptions=True)
    if answering:
        answering.close()
    await service.stop()


async def get_ready(pipe: SoundPipe | None) -> None:
    """Soloist waits for this: it is to find the pipe open and small (sound_pipe.py)."""
    if pipe:
        try:
            await asyncio.wait_for(pipe.wait_open(), PIPE_PATIENCE_S)
        except TimeoutError:
            pass  # the log says why; the box is served all the same
    tell_systemd("READY=1")


def main() -> None:
    parser = argparse.ArgumentParser(prog="sanja_bridge", description="The Spotify Bridge of the Sanja Box")
    parser.add_argument("--state-dir", type=Path, help="where the Pairing Code is kept")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("code", help="show the Pairing Code to enter in the Web App")
    serving = commands.add_parser("serve", help="run the bridge")
    # IPv4 only: an IPv6 address may be reachable from the internet.
    serving.add_argument("--host", default="0.0.0.0", help="address to listen on (default: all IPv4 addresses)")
    serving.add_argument("--port", type=int, default=DEFAULT_PORT, help="default: %(default)s; 0 picks a free one")
    serving.add_argument("--soloist-api", metavar="URL", help="Soloist's WebSocket API, e.g. ws://127.0.0.1:24726")
    serving.add_argument("--sound", type=Path, metavar="PIPE", help="the pipe with Soloist's sound")
    serving.add_argument("--soloist", type=Path, help="where the builds of Soloist are, to tell when it expires")
    serving.add_argument("--playing-socket", type=Path, help="where to answer whether something plays")
    arguments = parser.parse_args()
    if arguments.command == "serve" and (arguments.soloist_api is None) != (arguments.sound is None):
        parser.error("--soloist-api and --sound belong together; without both there is only the test tone")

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
        asyncio.run(serve(code, arguments))
    except OSError as error:
        sys.exit(f"cannot serve: {error}")


if __name__ == "__main__":
    main()
