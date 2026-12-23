"""Updates Soloist: python3 -m sanja_bridge.soloist_update run | recover

Run as root by sanja-soloist-update.service, every week by its timer and by
hand through "sanja-bridge update". A new build is on trial until its daemon
has started with the kept login. The file "trial" next to the builds names the
one to go back to, so that whatever ends the update early, a power cut
included, "recover" can undo it.
"""

import argparse
import fcntl
import logging
import os
import platform
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from dataclasses import dataclass
from datetime import datetime
from enum import Enum
from pathlib import Path
from typing import Protocol

from . import playing, soloist_api, soloist_expiry
from .soloist_builds import EXPIRED, BuildError, Builds, download, official_url

log = logging.getLogger(__name__)

ROOT = Path("/opt/sanja-bridge/soloist")
DATA = Path("/var/lib/sanja-bridge/soloist")
PLAYING_SOCKET = Path("/run/sanja-bridge-service/playing")
USER = "sanja-bridge"
API_PORT = 24726

NIGHT = range(1, 6)  # hours, local time
POSTPONED = 75  # exit code: not now, nothing is wrong


class Outcome(Enum):
    """What came of it, as "sanja-bridge update" and "sanja-bridge status" tell a Parent."""

    UPDATED = "Soloist ist aktualisiert."
    UPDATED_WITHOUT_LOGIN = (
        "Soloist ist aktualisiert, aber nicht mehr bei Spotify angemeldet. Neu verbinden: sudo sanja-bridge spotify"
    )
    NEWEST = "Soloist ist schon auf dem neuesten Stand."
    PLAYING = "Nicht aktualisiert: Es spielt etwas, oder es hat gerade erst aufgehört. Versucht es später noch einmal."
    CANNOT_TELL = (
        "Nicht aktualisiert: Es lässt sich nicht feststellen, ob gerade etwas spielt. "
        "Läuft alles? Das zeigt: sudo sanja-bridge status"
    )
    NOT_NIGHT = "Nicht aktualisiert: Von allein geschieht das nur nachts."
    UNREACHABLE = "Soloist konnte nicht heruntergeladen werden. Ist das Internet erreichbar? Die alte Version bleibt."
    UNUSABLE = "Die neue Version von Soloist ist unbrauchbar. Die alte bleibt."
    WENT_BACK = "Die neue Version von Soloist läuft nicht richtig. Die alte ist wieder in Betrieb."
    NOTHING_RUNS = "Die neue Version von Soloist läuft nicht richtig, und die alte auch nicht. Mehr zeigt: sudo sanja-bridge status"

    @property
    def exit_code(self) -> int:
        if self in (Outcome.UPDATED, Outcome.NEWEST):
            return 0
        return POSTPONED if self in (Outcome.PLAYING, Outcome.CANNOT_TELL, Outcome.NOT_NIGHT) else 1


class Daemon(Protocol):
    """Soloist, running from the build in use."""

    def start(self) -> None: ...
    def stop(self) -> None: ...
    def pid(self) -> int: ...  # 0 while it does not run
    def has_expired(self) -> bool: ...  # it says so itself
    def logged_in(self) -> bool | None: ...  # None if it does not answer


class SystemdDaemon:
    UNIT = "sanja-soloist.service"

    def start(self) -> None:
        self._systemctl("start", self.UNIT)

    def stop(self) -> None:
        self._systemctl("stop", self.UNIT)

    def pid(self) -> int:
        return int(self._show("MainPID") or 0)

    def has_expired(self) -> bool:
        return self._show("ExecMainStatus") == str(EXPIRED)

    def logged_in(self) -> bool | None:
        return soloist_api.logged_in(API_PORT, 5)

    def _show(self, name: str) -> str:
        return self._systemctl("show", "--property", name, "--value", self.UNIT)

    @staticmethod
    def _systemctl(*arguments: str) -> str:
        return subprocess.run(["systemctl", *arguments], check=True, stdout=subprocess.PIPE, text=True).stdout.strip()


@dataclass(frozen=True)
class Patience:
    start_s: float = 90  # until a new build answers and is logged in
    stay_s: float = 15  # that it has to keep running then
    look_every_s: float = 1


class Updater:
    def __init__(
        self,
        root: Path,
        data: Path,
        daemon: Daemon,
        fetch: Callable[[Path], None],
        ask_playing: Callable[[], bool | None],
        user: str | None = None,
        now: Callable[[], datetime] = datetime.now,
        sleep: Callable[[float], None] = time.sleep,
        patience: Patience = Patience(),
    ):
        """root: of the builds. data: Soloist's data directory, with the key and the login. user: who runs it."""
        self._root = root
        self._data = data
        self._kept_data = data.with_name(f"{data.name}.before-update")
        self._trial = root / "trial"
        self._builds = Builds(root, user)
        self._daemon = daemon
        self._fetch = fetch
        self._ask_playing = ask_playing
        self._user = user
        self._now = now
        self._sleep = sleep
        self._patience = patience

    def update(self, scheduled: bool) -> Outcome:
        """scheduled: only at night, but then it waits for the end of what plays."""
        # The timer is no guarantee: after a power cut the clock is wrong until
        # the internet corrects it, and the timer makes up for the time skipped.
        if scheduled and not self._is_night():
            return Outcome.NOT_NIGHT
        if hindrance := self._wait_until_nothing_plays(scheduled):
            return hindrance
        self.recover(restart=True)
        former = self._builds.current()
        if former is None:
            raise BuildError("no Soloist is installed")
        with tempfile.TemporaryDirectory() as temporary:
            archive = Path(temporary) / "soloist.tar.gz"
            try:
                self._fetch(archive)
            except BuildError as error:
                log.error("%s", error)
                return Outcome.UNREACHABLE
            try:
                build = self._builds.add(archive)
            except BuildError as error:
                log.error("%s", error)
                return Outcome.UNUSABLE
        if build == former:
            return Outcome.NEWEST
        if hindrance := self._wait_until_nothing_plays(scheduled):
            return hindrance
        return self._try(build, former)

    def recover(self, restart: bool) -> None:
        """Undoes an update that was cut off, if there is one.

        restart: Soloist may run already. Without it, it must not, as at boot.
        """
        if not self._trial.exists():
            return
        former = self._trial.read_text().strip()
        log.warning("an update did not finish, going back to build %s", former)
        if restart:
            self._daemon.stop()
        self._go_back(former)
        if restart:
            self._daemon.start()

    def _is_night(self) -> bool:
        return self._now().hour in NIGHT

    def _wait_until_nothing_plays(self, patiently: bool) -> Outcome | None:
        """What speaks against an update now, if anything."""
        while True:
            plays = self._ask_playing()
            # What plays is not interrupted even then: that Soloist still works.
            if plays is False or (plays is None and self._has_expired()):
                return None
            if not patiently or not self._is_night():
                return Outcome.PLAYING if plays else Outcome.CANNOT_TELL
            self._sleep(60)

    def _has_expired(self) -> bool:
        return self._daemon.has_expired() or soloist_expiry.installed_days_left(self._root) == 0

    def _try(self, build: str, former: str) -> Outcome:
        was_logged_in = self._is_logged_in()
        self._as_user('rm -rf "$2"')  # of another update
        self._write_trial(former)
        try:
            self._daemon.stop()
            # Also the data: a new build may change it so that the old one cannot use it.
            self._as_user('rm -rf "$2.new" && cp -a "$1" "$2.new" && mv "$2.new" "$2"')
            self._builds.use(build)
            os.sync()
            self._daemon.start()
            log.info("trying build %s instead of %s", build, former)
            login = self._runs(login_needed=was_logged_in)
        except (OSError, subprocess.SubprocessError) as error:
            log.error("cannot switch to build %s: %s", build, error)
            login = None
        if login is None:
            self._daemon.stop()
            self._go_back(former)
            self._daemon.start()
            runs_again = self._has_expired() or self._runs(login_needed=was_logged_in) is not None
            return Outcome.WENT_BACK if runs_again else Outcome.NOTHING_RUNS
        self._trial.unlink()
        self._as_user('rm -rf "$2"')
        if not login and self._was_ever_connected():
            return Outcome.UPDATED_WITHOUT_LOGIN
        return Outcome.UPDATED

    def _is_logged_in(self) -> bool:
        """Of the build in use. It may have started just now, like after the installer, and then needs a moment."""
        deadline = time.monotonic() + self._patience.start_s
        while not (login := self._daemon.logged_in()) and self._was_ever_connected() and self._daemon.pid():
            if time.monotonic() > deadline:
                break
            self._sleep(self._patience.look_every_s)
        return login is True

    def _runs(self, login_needed: bool) -> bool | None:
        """Whether the daemon that was just started is logged in; None if it does not run properly."""
        login_expected = login_needed or self._was_ever_connected()
        pid = self._daemon.pid()
        login = None
        deadline = time.monotonic() + self._patience.start_s
        while time.monotonic() < deadline:
            if not pid or self._daemon.pid() != pid:
                log.error("Soloist ended right after its start")
                return None
            login = self._daemon.logged_in()
            if login or (login is False and not login_expected):
                break
            self._sleep(self._patience.look_every_s)
        if login is None or (login_needed and not login):
            log.error("Soloist %s", "does not answer" if login is None else "is not logged in to Spotify any more")
            return None
        self._sleep(self._patience.stay_s)
        if self._daemon.pid() != pid:
            log.error("Soloist ended soon after its start")
            return None
        return login

    def _was_ever_connected(self) -> bool:
        try:
            return (self._data / "spotify-connected").exists()
        except OSError:
            return False

    def _go_back(self, former: str) -> None:
        """Every step can be repeated if this one is cut off as well."""
        self._as_user('[ ! -d "$2" ] || { rm -rf "$1" && mv "$2" "$1"; }')
        self._as_user('rm -rf "$2.new"')
        self._builds.use_only(former)
        os.sync()
        self._trial.unlink()

    def _write_trial(self, former: str) -> None:
        draft = self._trial.with_name(".trial")
        draft.write_text(former)
        os.sync()
        draft.replace(self._trial)

    def _as_user(self, script: str) -> None:
        """$1: Soloist's data, $2: the kept copy. Its owner could put links there to mislead root."""
        account = {"user": self._user, "group": self._user, "extra_groups": []} if self._user else {}
        subprocess.run(["sh", "-c", script, "sh", self._data, self._kept_data], check=True, cwd="/", umask=0o077,
                       **account)  # fmt: skip


def main() -> None:
    parser = argparse.ArgumentParser(description="Update Soloist")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("run", help="update now; at night and patiently if systemd's timer started it")
    recovering = commands.add_parser("recover", help="undo an update that was cut off")
    recovering.add_argument("--restart", action="store_true", help="Soloist may run already; start it again")
    arguments = parser.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(levelname)s %(message)s")

    updater = Updater(ROOT, DATA, SystemdDaemon(), lambda path: download(official_url(platform.machine()), path),
                      lambda: playing.ask(PLAYING_SOCKET), USER)  # fmt: skip
    with open(ROOT / ".lock", "w") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            log.info("an update is running")
            return
        try:
            if arguments.command == "recover":
                updater.recover(arguments.restart)
                return
            outcome = updater.update(scheduled="TRIGGER_UNIT" in os.environ)
        except (BuildError, OSError, subprocess.SubprocessError) as error:
            sys.exit(f"cannot update Soloist: {error}")
    days = soloist_expiry.installed_days_left(ROOT)
    log.info("%s Days left: %s", outcome.value, "unknown" if days is None else days)
    if outcome is not Outcome.NOT_NIGHT:
        (ROOT / "last-update").write_text(f"{datetime.now():%d.%m.%Y, %H:%M} Uhr: {outcome.value}\n")
    sys.exit(outcome.exit_code)


if __name__ == "__main__":
    main()
