"""One run of Soloist with its sound going to the meter, as on the bridge."""

import shutil
import subprocess
import time
from pathlib import Path

from . import processes
from .judging import Verdict, judge
from .meter import SoundMeter
from .soloist import Client, Installation, SoloistGone
from .spotify import WebApi

LOGIN_S = 60


class TakenOver(Exception):
    """Another device of the account plays now, so nothing can be measured."""


class PulseAudio:
    """A private daemon whose only output is a pipe; the reader sets the pace."""

    def __init__(self, directory: Path):
        # Left-overs of a killed run would only be in the way.
        shutil.rmtree(directory, ignore_errors=True)
        directory.mkdir(mode=0o700)
        self.pipe = directory / "soloist.pcm"
        socket = directory / "native"
        config = directory / "bridge.pa"
        config.write_text(
            f"load-module module-native-protocol-unix socket={socket} auth-anonymous=1\n"
            f"load-module module-pipe-sink sink_name=soloist file={self.pipe} format=s16le rate=44100 channels=2\n"
        )
        own = {
            "HOME": str(directory), "XDG_RUNTIME_DIR": str(directory), "PULSE_RUNTIME_PATH": str(directory),
            "PULSE_STATE_PATH": str(directory), "PATH": "/usr/bin:/bin",
        }  # fmt: skip
        # PIPEWIRE_RUNTIME_DIR keeps Soloist from finding a PipeWire, which it would prefer.
        self.environment = {
            "PULSE_SERVER": f"unix:{socket}", "PULSE_SINK": "soloist", "PIPEWIRE_RUNTIME_DIR": str(directory),
        }  # fmt: skip
        self._process = processes.start(
            ["pulseaudio", "--daemonize=no", "-n", "--exit-idle-time=-1", f"--file={config}"],
            env=own, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )  # fmt: skip
        deadline = time.monotonic() + 10
        while not (socket.exists() and self.pipe.exists()):
            if self._process.poll() is not None or time.monotonic() > deadline:
                self.stop()
                raise SoloistGone("PulseAudio startet nicht.")
            time.sleep(0.05)

    def __enter__(self) -> "PulseAudio":
        return self

    def __exit__(self, *_) -> None:
        self.stop()

    def stop(self) -> None:
        processes.end(self._process)


class Session:
    def __init__(self, installation: Installation, state: Path, api: WebApi | None = None, pace: float = 1.1):
        self._api = api
        self._open: list = []
        self.began = time.monotonic()
        self.context = ""  # what Soloist called the Context started last
        try:
            pulse = PulseAudio(state / "run")
            self._open.append(pulse.stop)
            self.meter = SoundMeter(pulse.pipe, pace)
            self.meter.start()
            self._open.append(self.meter.stop)
            process = installation.start(
                pulse.environment, "--ws", "127.0.0.1:0", "--initial-volume", "100", "--volume-passthrough"
            )
            self._open.append(process.stop)
            self.client = Client(installation, process)
            self._open.append(self.client.close)
            if not self.client.wait(lambda: self.client.logged_in, LOGIN_S):
                raise SoloistGone("Soloist ist nicht mehr angemeldet.")
        except BaseException:
            self.close()
            raise

    def __enter__(self) -> "Session":
        return self

    def __exit__(self, *_) -> None:
        self.close()

    def close(self) -> None:
        while self._open:
            self._open.pop()()

    # --- what the tests do with it ------------------------------------------

    def start(self, context: str, index: int = 0, position_ms: int = 0) -> tuple[float, bool]:
        """Starts like the box does; when that was, and whether Soloist plays."""
        client = self.client
        device = self._api.device()
        if device is None:
            raise SoloistGone("Spotify kennt kein Gerät „Sanja Box“. Gehören Kopplung und Anmeldung zum selben Konto?")
        at = time.monotonic()
        client.note_restart(at)
        self.meter.fresh_start()
        self._api.play(device, context, index, position_ms)
        playing = client.wait(lambda: client.status == "playing" and client.playing_since(at), 20)
        client.wait(lambda: client.context == context, 3)
        # Soloist may call it something else; what counts later is a change.
        self.context = client.context
        return at, bool(playing)

    def check_active(self) -> None:
        since = self.client.inactive_since
        if since is not None and time.monotonic() - since > 3:
            raise TakenOver("Ein anderes Gerät hat die Wiedergabe übernommen.")

    def more_tracks(self) -> bool:
        return any(entry.get("source") == "context" for entry in self.client.upcoming)

    def verdict(self) -> Verdict:
        """Judges the whole session; ends the measuring."""
        self.meter.stop()
        return judge(self.client.timeline, self.meter.silences, self.meter.missing, time.monotonic())
