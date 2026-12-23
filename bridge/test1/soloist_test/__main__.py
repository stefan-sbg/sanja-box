"""The guided Test 1. Start it with test1.sh."""

import argparse
import fcntl
import json
import os
import re
import shutil
import signal
import subprocess
import sys
from pathlib import Path

from . import checks, system
from .console import ask, ask_secret, ask_until, confirm, say
from .privacy import read_json, redact, write_private
from .report import FAIL, PASS, TITLES, UNCLEAR, Report, Result
from .soloist import DOWNLOAD, Installation, SoloistGone
from .spotify import ACCOUNTS, API, REDIRECT_URI, ApiError, NotAuthorised, WebApi

TIMES = {
    "kopplung": "etwa 3 Minuten, mit dem Handy",
    "start": "etwa 3 Minuten, mit ein paar Fragen",
    "uebergang": "etwa 3 Minuten",
    "weiter": "etwa 2 Minuten",
    "ereignisse": "etwa 2 Minuten, mit einer Frage",
    "dauer": "etwa 1 Stunde (oder ein kürzerer Probelauf)",
}


class Abort(Exception):
    """The Parent or the system ended the script."""


class Test1:
    def __init__(self, options: argparse.Namespace):
        base = Path(os.environ.get("XDG_STATE_HOME") or Path.home() / ".local/state")
        self.state = base / "sanja-box-test1"
        self.state.mkdir(parents=True, exist_ok=True)
        self.state.chmod(0o700)
        # For the rehearsal: the address of the simulated Spotify (tests/).
        simulated = os.environ.get("SANJA_TEST1_SPOTIFY")
        self.rehearsal = simulated is not None
        self.download = simulated or DOWNLOAD
        self.options = options
        self.installation = Installation(self.state)
        self.tokens = self.state / "web-api.json"
        self.api = WebApi(self.tokens, simulated or ACCOUNTS, f"{simulated}/v1" if simulated else API)
        self.report = Report(self.state / "results.json")
        self._lock = open(self.state / "lock", "w")
        try:
            fcntl.flock(self._lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise Abort("Das Skript läuft schon in einem anderen Fenster.") from None

    # --- preparing ------------------------------------------------------------

    def prepare(self) -> None:
        missing = system.missing_packages()
        version = self.installation.version()
        # Builds expire after 90 days; the old one is of no use then.
        outdated = version is not None and self._expired()
        say("Auf diesen Raspberry Pi kommt:")
        for package in system.PACKAGES:
            say(f"  - {package} (Debian-Paket): {'wird installiert' if package in missing else 'schon da'}")
        fresh = version is None or outdated
        say(f"  - Soloist von Spotify: {'wird geladen' if fresh else 'schon da'}")
        say(f"  - alles andere liegt in {self.state}")
        say()
        if fresh:
            self._agree()
        if missing:
            say("Für die Pakete fragt sudo vielleicht nach deinem Passwort.")
            added = system.install(missing)
            known = read_json(self.state / "packages.json", [])
            write_private(self.state / "packages.json", json.dumps(sorted({*known, *added})))
            say(f"Neu installiert: {', '.join(added)}")
        if fresh:
            say("Soloist wird geladen …")
            try:
                self.installation.download(self.download)
            except OSError as error:
                raise Abort(f"Soloist lässt sich nicht laden: {error}") from None
            version = self.installation.version()
            if version is None:
                raise Abort("Das geladene Soloist startet nicht.")
            (self.state / "expired").unlink(missing_ok=True)
        write_private(self.state / "version.json", json.dumps(version))
        say(f"Installiert: {version}")
        say()
        if not self.installation.has_key:
            self._ask_key()

    def _expired(self) -> bool:
        return (self.state / "expired").exists()

    def _agree(self) -> None:
        say("Soloist ist ein Programm von Spotify. Wer es lädt und benutzt, nimmt Spotifys Bedingungen an:")
        say("  https://developer.spotify.com/terms")
        say("  https://developer.spotify.com/policy")
        say("  https://www.spotify.com/legal/end-user-agreement/")
        say("Dieser Test misst den Ton nur und speichert keinen.")
        if ask("Wenn du einverstanden bist, tippe „ja“").lower() != "ja":
            raise Abort("Ohne deine Zustimmung wird nichts geladen.")

    def _ask_key(self) -> None:
        say("Soloist braucht einen API-Key von Spotify:")
        say("  1. Öffne https://developer.spotify.com/dashboard/soloist")
        say("  2. Melde dich an (das Konto braucht Spotify Premium) und erzeuge einen API-Key.")
        say("Der Key ist geheim. Beim Einfügen siehst du nichts, das ist richtig so.")
        while True:
            key = ask_secret("API-Key einfügen und Enter")
            if re.fullmatch(r"[!-~]{1,4096}", key) and self.installation.save_key(key):
                return
            say("Das sieht nicht nach einem API-Key aus. Bitte noch einmal.")

    def authorise(self) -> None:
        if self.api.authorised:
            try:
                self.api.account_name()
                return
            except NotAuthorised:
                say("Die Anmeldung bei Spotify gilt nicht mehr.")
        say()
        say("Damit das Skript Musik starten kann, wie später die Box, braucht es Zugriff auf das Konto:")
        say("  1. Öffne https://developer.spotify.com/dashboard und dort deine App für die Box")
        say("     (oder lege eine an: „Create app“, API „Web API“).")
        say("  2. Trage unter „Settings“ diese zusätzliche Redirect URI ein und speichere:")
        say(f"       {REDIRECT_URI}")
        say("  3. Unter „User Management“ muss das Spotify-Konto des Kindes stehen.")
        while True:
            client_id = ask_until(
                "Client ID der App", lambda text: text if re.fullmatch(r"[0-9a-fA-F]{32}", text) else None,
                "Die Client ID hat 32 Zeichen, nur Ziffern und a bis f.",
            )  # fmt: skip
            login = self.api.begin(client_id)
            say()
            say("Öffne diese Adresse auf einem Computer oder Handy, am besten in einem privaten Fenster,")
            say("und melde dich mit dem Spotify-Konto des Kindes an:")
            say()
            say(login.url)
            say()
            say("Danach zeigt der Browser eine Fehlerseite. Das ist richtig so.")
            say("Kopiere die ganze Adresse aus der Adresszeile (sie beginnt mit http://127.0.0.1:8888).")
            try:
                self.api.finish(login, ask("Adresse einfügen"))
                name = self.api.account_name()
            except (NotAuthorised, ApiError) as error:
                say(f"{error} Bitte noch einmal.")
                continue
            if confirm(f"Angemeldet als „{name}“. Ist das das Konto des Kindes?"):
                return
            self.forget_tokens()

    def forget_tokens(self) -> None:
        self.tokens.unlink(missing_ok=True)
        self.api.forget()

    # --- testing --------------------------------------------------------------

    def test(self, names: list[str]) -> None:
        for name in names:
            say(f"  {list(TITLES).index(name) + 1}. {TITLES[name]}: {TIMES[name]}")
        say("Am besten bleibt die SSH-Verbindung die ganze Zeit offen (Computer nicht schlafen lassen).")
        say()
        minutes = self.options.minuten or 60
        if "dauer" in names and self.options.minuten is None:
            say("Der lange Test braucht 60 Minuten. Kürzer geht als Probelauf, zählt dann aber nicht.")
            minutes = ask_until("Wie viele Minuten?", _minutes, "Bitte eine Zahl von 1 bis 600.", "60")
        self.prepare()
        setup = checks.Setup(self.state, self.installation, self.api, minutes, self.options.tempo)
        if "kopplung" not in names and not self.installation.paired:
            say("Soloist ist noch nicht gekoppelt, das kommt zuerst.")
            names = ["kopplung", *names]
        for name in names:
            if name != "kopplung" and not self.tokens_ready():
                self.authorise()
            say()
            say(f"=== {list(TITLES).index(name) + 1}. {TITLES[name]} ===")
            result = self._run(name, setup)
            self.report.add(name, result)
            say(f"--> {result.status}")
            if any("abgelaufen" in line for line in result.lines):
                (self.state / "expired").touch()
            if name == "kopplung" and result.status != PASS:
                say("Ohne Kopplung gehen die anderen Tests nicht.")
                break
        self.show_report()

    def _run(self, name: str, setup: checks.Setup) -> Result:
        try:
            return checks.run(name, setup)
        except NotAuthorised as error:
            return Result(UNCLEAR, [str(error)])
        except ApiError as error:
            # Only a clear refusal says something about the account.
            refused = 400 <= error.status < 500 and error.status != 429
            return Result(FAIL if refused else UNCLEAR, [redact(str(error))])

    def tokens_ready(self) -> bool:
        if not self.api.authorised:
            return False
        try:
            self.api.account_name()
        except NotAuthorised:
            return False
        except ApiError as error:
            raise Abort(str(error)) from None
        return True

    def show_report(self) -> None:
        version = read_json(self.state / "version.json", "Soloist nicht installiert")
        text = self.report.text([system.description(), version], self.rehearsal)
        path = self.state / "bericht.txt"
        write_private(path, text)
        say()
        say(text)
        say(f"Der Bericht liegt in {path}")
        say("Wiederholen geht einzeln, zum Beispiel: ./test1.sh --test weiter")

    # --- tidying up -------------------------------------------------------------

    def drop_temporary(self) -> None:
        self.installation.drop_cache()
        shutil.rmtree(self.state / "run", ignore_errors=True)

    def tidy_up(self) -> None:
        self.drop_temporary()
        if self.tokens.exists() or self.installation.data.exists():
            say()
            say("Gespeichert sind noch: der Zugriff auf das Spotify-Konto, der API-Key und die Kopplung.")
            if confirm("Zugangsdaten jetzt löschen? Für weitere Tests brauchst du sie dann neu."):
                self.forget_tokens()
                self.installation.forget_login()
                say("Gelöscht. Ganz beenden kannst du den Zugriff unter https://www.spotify.com/account/apps/")
                say("und den API-Key unter https://developer.spotify.com/dashboard/soloist.")
        packages = read_json(self.state / "packages.json", [])
        if packages or self.installation.program.exists():
            things = "Soloist" + (f" und die installierten Pakete ({', '.join(packages)})" if packages else "")
            if confirm(f"{things} entfernen?"):
                self.installation.remove()
                self.forget_tokens()
                for name in ("contexts.json", "expired"):
                    (self.state / name).unlink(missing_ok=True)
                if system.remove(packages):
                    (self.state / "packages.json").unlink(missing_ok=True)
                say(f"Entfernt. Bericht und Aufzeichnung bleiben in {self.state}")


def _minutes(text: str) -> int | None:
    return int(text) if text.isdigit() and 1 <= int(text) <= 600 else None


def _parse() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        prog="test1.sh", add_help=False, usage="./test1.sh [Optionen]",
        description="Prüft, ob Soloist auf diesem Raspberry Pi mit dem Spotify-Konto des Kindes funktioniert.",
    )  # fmt: skip
    options = parser.add_argument_group("Optionen")
    options.add_argument("--hilfe", "-h", "--help", action="help", help="zeigt diese Hilfe")
    options.add_argument("--test", action="append", choices=list(TITLES), help="nur diesen Test; mehrfach möglich")
    options.add_argument("--minuten", type=_minutes, help="Länge des langen Tests; unter 60 nur ein Probelauf")
    options.add_argument("--tempo", type=float, default=1.1, help="Lesetempo, normal ist 1.1")
    options.add_argument("--bericht", action="store_true", help="zeigt den letzten Bericht")
    options.add_argument("--aufraeumen", action="store_true", help="löscht Zugangsdaten, Soloist und Pakete")
    return parser.parse_args()


def _menu() -> list[str] | str:
    say("  1  Alle Tests")
    say("  2  Einen Test (wiederholen)")
    say("  3  Bericht zeigen")
    say("  4  Aufräumen")
    choice = ask_until("Auswahl", lambda text: text if text in ("1", "2", "3", "4") else None, "Bitte 1 bis 4.", "1")
    if choice == "1":
        return list(TITLES)
    if choice == "2":
        for number, title in enumerate(TITLES.values(), 1):
            say(f"  {number}  {title}")
        return ask_until(
            "Welcher Test?", lambda text: [list(TITLES)[int(text) - 1]] if text in tuple("123456") else None,
            "Bitte 1 bis 6.",
        )  # fmt: skip
    return "bericht" if choice == "3" else "aufraeumen"


def _ended_by(signum: int, _frame) -> None:
    for further in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(further, signal.SIG_IGN)  # let the tidying up finish
    raise Abort(f"Beendet ({signal.Signals(signum).name}).")


def main() -> int:
    options = _parse()
    test = None
    os.umask(0o077)
    if os.geteuid() == 0:
        say("Bitte ohne sudo starten. Das Skript fragt selbst, wenn es Rechte braucht.")
        return 2
    for signum in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(signum, _ended_by)
    try:
        say("Test 1: Funktioniert Soloist mit dem Spotify-Konto des Kindes?")
        test = Test1(options)
        if test.rehearsal:
            say("GENERALPROBE mit simuliertem Spotify")
        if problem := system.check(test.rehearsal):
            raise Abort(problem)
        say()
        if system.is_active("sanja-soloist.service") and not (options.bericht or options.aufraeumen):
            say("Hier läuft schon die fertige Bridge, auch sie heißt in der App „Sanja Box“.")
            say("Anhalten:  sudo systemctl stop sanja-bridge.target")
            say("Danach wieder starten:  sudo systemctl start sanja-bridge.target")
            raise Abort("Der Test geht nur, wenn sie angehalten ist.")
        chosen = options.test or ("bericht" if options.bericht else "aufraeumen" if options.aufraeumen else _menu())
        if chosen == "bericht":
            test.show_report()
            return 0
        if chosen != "aufraeumen":
            test.test([name for name in TITLES if name in chosen])
        test.tidy_up()
        return 1 if chosen != "aufraeumen" and any(
            name in test.report.results and test.report.results[name].status == FAIL for name in chosen
        ) else 0  # fmt: skip
    except (KeyboardInterrupt, EOFError):
        problem = "Abgebrochen. Es läuft nichts weiter."
    except (Abort, SoloistGone) as error:
        problem = str(error)
    except subprocess.CalledProcessError as error:
        problem = f"Ein Befehl ist fehlgeschlagen: {' '.join(map(str, error.cmd[:3]))}"
    finally:
        if test:
            test.drop_temporary()
    try:
        say()
        say(problem)
        if test and (test.tokens.exists() or test.installation.data.exists()):
            say("Zugangsdaten sind noch gespeichert. Löschen: ./test1.sh --aufraeumen")
    except OSError:
        pass  # the terminal is gone
    return 2


if __name__ == "__main__":
    sys.exit(main())
