"""The six tests. Each one returns a Result for the report."""

import json
import statistics
import time
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path

from . import system
from .avahi import avahi_stopped
from .console import ask, ask_until, confirm, say
from .links import parse_context, parse_offset
from .meter import RATE
from .privacy import Anonymiser, read_json, write_private
from .report import FAIL, PASS, TRIAL, UNCLEAR, Result
from .session import PulseAudio, Session, TakenOver
from .soloist import EXPIRED, Installation, SoloistGone
from .spotify import WebApi

SKIPS = 20
STUCK_S = 10
SILENT_NEXT_S = 5
KINDS = {"playlist": "Playlist", "album": "Album", "show": "Podcast"}
HINTS = {
    "playlist": " (mindestens 25 Tracks, am besten eine eigene über 1 Stunde)",
    "album": " (mindestens 3 Tracks)",
    "show": " (mindestens 3 Folgen)",
}


@dataclass
class Setup:
    state: Path
    installation: Installation
    api: WebApi
    minutes: int = 60
    pace: float = 1.1

    def session(self) -> Session:
        return Session(self.installation, self.state, self.api, self.pace)

    def context(self, kind: str) -> str:
        """The Context to test with; asked for once and then remembered."""
        path = self.state / "contexts.json"
        known = read_json(path, {})
        if kind not in known:
            article = "einer" if kind == "playlist" else "einem"
            known[kind] = ask_until(
                f"Link zu {article} {KINDS[kind]}{HINTS[kind]}",
                lambda text: parse_context(text, kind),
                f"Das ist kein Link zu {article} {KINDS[kind]}. In der Spotify-App: Teilen, Link kopieren.",
            )
            write_private(path, json.dumps(known))
        return known[kind]


def clock(seconds: float) -> str:
    return f"{int(seconds) // 60}:{int(seconds) % 60:02d}"


def counted(text: str) -> int | None:
    return int(text) if text.isdigit() and int(text) else None


def number(value: float, digits: int = 1) -> str:
    return f"{value:.{digits}f}".replace(".", ",")


# --- 1 ------------------------------------------------------------------------


def kopplung(setup: Setup) -> Result:
    say("Soloist meldet sich gleich im WLAN als „Sanja Box“. Du brauchst ein Handy mit der")
    say("Spotify-App, angemeldet mit dem Spotify-Konto des Kindes, im selben Netz.")
    say("Falls avahi läuft, wird es so lange angehalten und danach wieder gestartet. Der Name")
    say("„….local“ geht so lange nicht; deine Verbindung bleibt bestehen.")
    for warning in system.network_warnings():
        say(f"Hinweis: {warning}")
    ask("Enter, um die Kopplung zu starten")
    setup.installation.paired = False
    while True:
        problem = _pair(setup.installation, setup.state)
        if problem is None:
            break
        say(problem)
        if not confirm("Noch einmal versuchen?"):
            return Result(FAIL, [problem])
    say("Gekoppelt. Jetzt wird Soloist zweimal neu gestartet, ohne dass du etwas tun musst.")
    for attempt in (1, 2):
        try:
            with setup.session():
                pass
        except SoloistGone as gone:
            return Result(FAIL, ["Kopplung gelungen.", f"Nach Neustart {attempt}: {gone}"])
    setup.installation.paired = True
    return Result(PASS, ["Kopplung gelungen.", "Die Anmeldung hat 2 Neustarts überstanden."])


def _pair(installation: Installation, state: Path, patience_s: float = 600) -> str | None:
    """None if it worked, otherwise what went wrong."""
    # Soloist gets its sound output here too, in case it wants one to start.
    with avahi_stopped(state), PulseAudio(state / "run") as pulse:
        if system.discovery_port_taken():
            say("Hinweis: Ein anderes Programm belegt den Anschluss 5353. Vielleicht siehst du „Sanja Box“ nicht.")
        process = installation.start(pulse.environment, "--pair", "--verbose")
        try:
            say()
            say("Wähle jetzt in der Spotify-App unter „Geräte“ (Lautsprecher-Symbol): Sanja Box")
            say("Ich warte höchstens 10 Minuten. Abbrechen mit Strg+C.")
            deadline = time.monotonic() + patience_s
            while time.monotonic() < deadline:
                code = process.exit_code()
                refused = _refusal(process.messages)
                if code == 0:
                    return None
                if refused:
                    return f"Spotify lehnt die Anmeldung ab: {refused}"
                if code == EXPIRED:
                    return "Diese Soloist-Version ist abgelaufen. Starte das Skript neu, dann wird sie neu geladen."
                if code is not None:
                    last = process.messages[-1] if process.messages else "ohne Meldung"
                    return f"Soloist hat sich beendet (Code {code}): {last}"
                time.sleep(0.2)
            return "In 10 Minuten hat sich niemand verbunden."
        finally:
            process.stop()


def _refusal(messages: list[str]) -> str | None:
    """Spotify's refusal, preferably the line with the code in it (spotify/soloist#41)."""
    refusals = [line for line in list(messages) if "denied" in line.lower()]
    return next((line for line in refusals if "session_" in line), refusals[-1] if refusals else None)


# --- 2 ------------------------------------------------------------------------


def start(setup: Setup) -> Result:
    say("Je eine Playlist, ein Album und ein Podcast werden mitten im Inhalt gestartet.")
    contexts = {name: setup.context(kind) for kind, name in KINDS.items()}
    wanted = []
    for name, context in contexts.items():
        while True:
            index = ask_until(f"{name}: Ab welchem Track? Track-Nummer", counted, "Bitte eine Zahl ab 1.", "2") - 1
            track, total = setup.api.track(context, index)
            if total is None or index < total:
                break
            say(f"So viele Tracks gibt es dort nicht, nur {total}.")
        offset = ask_until(f"{name}: Ab welcher Stelle?", parse_offset, "Bitte so: 0:30", "0:30")
        wanted.append((name, context, index, offset, track))
    lines, passed = [], True
    with setup.session() as session:
        for name, context, index, offset, track in wanted:
            say(f"{name}, Track {index + 1} ab {clock(offset)} …")
            problems, delay = _check_start(session, context, index, offset, track)
            passed = passed and not problems
            sound = f", Ton nach {number(delay)} s" if delay is not None else ""
            lines.append(f"{name}: {'; '.join(problems) if problems else 'richtig gestartet'}{sound}")
            say(f"  {lines[-1]}")
            session.check_active()
    return Result(PASS if passed else FAIL, lines)


def _check_start(session: Session, context: str, index: int, offset: int, track: dict | None):
    client = session.client
    at, playing = session.start(context, index, offset * 1000)
    if not playing:
        return ["spielt nicht (kein „playing“ in 20 s)"], None
    problems = [] if client.context == context else ["meldet einen anderen Inhalt"]
    # Until Soloist reports the start, the end of the previous Context is heard.
    reported = client.playing_since(at)
    waited = session.meter.wait_for_sound(reported, STUCK_S)
    delay = None if waited is None else reported + waited - at
    if delay is None:
        problems.append("kein Ton")
    name = client.item.get("decorations", {}).get("identity", {}).get("name", "")
    if track is None:
        # Spotify lists the Tracks of the account's own playlists only.
        if not confirm(f"Soloist spielt jetzt „{name}“. Ist das Track {index + 1}?"):
            problems.append("falscher Track")
    elif client.item.get("uri") != track.get("uri") and name != track.get("name"):
        problems.append("falscher Track")
    anchor = next(
        (event["position"] for when, event in client.events
         if when >= at and event.get("position", {}).get("speed", 0) > 0),
        None,
    )  # fmt: skip
    if anchor is None:
        problems.append("keine Stelle gemeldet")
    elif not offset - 2 <= anchor["position_ms"] / 1000 <= offset + 5:
        problems.append(f"falsche Stelle ({clock(anchor['position_ms'] / 1000)} statt {clock(offset)})")
    return problems, delay


# --- 3 ------------------------------------------------------------------------


def uebergang(setup: Setup) -> Result:
    say("Die letzten 12 Sekunden eines Tracks werden gespielt. Danach muss der nächste von")
    say("selbst folgen, mit Ton. Je 2-mal bei Playlist, Album und Podcast.")
    contexts = {name: setup.context(kind) for kind, name in KINDS.items()}
    lines, passed, checked = [], True, 0
    with setup.session() as session:
        for name, context in contexts.items():
            for index in (0, 1):
                outcome = _natural_end(session, context, index)
                if outcome is None:
                    continue  # the Context has no further Track
                checked += 1
                good, text = outcome
                passed = passed and good
                lines.append(f"{name}, nach Track {index + 1}: {text}")
                say(f"  {lines[-1]}")
                session.check_active()
        silences = session.verdict().changes
    if silences:
        lines.append(f"Längste Stille beim Wechsel: {number(max(silences), 2)} s")
    if not checked:
        return Result(UNCLEAR, ["Kein Inhalt hat mehr als einen Track."])
    return Result(PASS if passed else FAIL, lines)


def _natural_end(session: Session, context: str, index: int) -> tuple[bool, str] | None:
    client = session.client
    _, playing = session.start(context, index)
    if not playing:
        return False, "Start misslungen"
    client.wait(lambda: client.upcoming, 3)
    if not session.more_tracks():
        return None
    duration_ms = client.item.get("decorations", {}).get("playback", {}).get("duration_ms")
    if not duration_ms:
        return False, "Soloist meldet keine Länge"
    first = client.item.get("uri")
    left_s = min(12, duration_ms / 1000)
    at, playing = session.start(context, index, int(duration_ms - left_s * 1000))
    if not playing:
        return False, "Start misslungen"
    playing_since = client.timeline[-1][0]
    changed = client.wait(lambda: client.first("track_changed", playing_since + 0.5), left_s + 15)
    if not changed or changed[1]["item"].get("uri") == first:
        return False, "Der nächste Track kam nicht"
    # What comes in the first second may still be the end of the old Track.
    if session.meter.wait_for_sound(changed[0] + 1, SILENT_NEXT_S + 1) is None:
        return False, "Der nächste Track bleibt stumm"
    # The reader is up to 10 % faster than the music, so this is a rough value.
    early = left_s - (changed[0] - playing_since)
    hint = f", aber {number(early)} s zu früh (Überblenden oder Mix eingeschaltet?)" if early > 3 else ""
    return True, f"nächster Track mit Ton{hint}"


# --- 4 ------------------------------------------------------------------------


def weiter(setup: Setup) -> Result:
    context = setup.context("playlist")
    say(f"Jetzt wird {SKIPS}-mal weitergeschaltet.")
    stuck: list[int] = []
    revived, delays = 0, []
    with setup.session() as session:
        client = session.client
        if not session.start(context)[1] or session.meter.wait_for_sound(session.began, STUCK_S) is None:
            return Result(FAIL, ["Die Playlist startet nicht."])
        for skip in range(1, SKIPS + 1):
            session.check_active()
            if not session.more_tracks():
                session.start(context)
                time.sleep(1)
            at = time.monotonic()
            session.meter.fresh_start()
            client.send("skip_next")
            if (delay := _sound_after_skip(session, at)) is not None:
                delays.append(delay)
                time.sleep(1.5)
                continue
            session.check_active()
            stuck.append(skip)
            say(f"  Nr. {skip} hängt.")
            again = time.monotonic()
            client.send("play")
            if client.wait(lambda: client.status == "playing", 5) and session.meter.wait_for_sound(again, 5):
                revived += 1
            else:
                session.start(context)
    lines = [f"{SKIPS - len(stuck)} von {SKIPS} haben geklappt."]
    if delays:
        lines.append(f"Neuer Ton nach {number(statistics.median(delays))} s, höchstens {number(max(delays))} s.")
    if stuck:
        lines.append(f"Hängen geblieben: Nr. {', '.join(map(str, stuck))}")
        lines.append(f"Davon lief es nach „Play“ weiter: {revived}")
    return Result(FAIL if stuck else PASS, lines)


def _sound_after_skip(session: Session, at: float) -> float | None:
    """Seconds until the next Track is heard, None if it got stuck."""
    client = session.client

    def settled() -> bool:
        changed = client.first("track_changed", at)
        return bool(changed and client.status == "playing" and client.playing_since(at))

    if not client.wait(settled, STUCK_S):
        return None
    playing = client.playing_since(at)
    waited = session.meter.wait_for_sound(playing, max(1.0, STUCK_S - (playing - at)))
    return None if waited is None else playing + waited - at


# --- 5 ------------------------------------------------------------------------


def ereignisse(setup: Setup) -> Result:
    context = setup.context("album")
    say("Jetzt wird aufgezeichnet, was Soloist bei Start, Pause, Weiter und am Ende meldet.")
    say("Titel und Namen werden dabei weggelassen.")
    _, total = setup.api.track(context, 0)
    if total is None:
        total = ask_until("Wie viele Tracks hat das Album?", counted, "Bitte eine Zahl.")
    recording = Recording(setup.state / "ereignisse.jsonl")
    lines, endings = [], set()
    with setup.session() as session:
        client = session.client
        with recording.section(session, "start"):
            if not session.start(context)[1]:
                return Result(FAIL, ["Das Album startet nicht."])
            time.sleep(4)
        with recording.section(session, "pause"):
            client.send("pause")
            time.sleep(1)
            lines.append(f"In der Pause: {_what_comes(session, 4)}")
        with recording.section(session, "fortsetzen"):
            client.send("play")
            time.sleep(3)
        if total > 1:
            with recording.section(session, "weiter"):
                client.send("skip_next")
                time.sleep(4)
        for attempt in (1, 2):
            with recording.section(session, "ende"):
                ending = _end_of_context(session, context, total)
            endings.add(ending)
            lines.append(f"Am Ende des Albums: {ending}")
            say(f"  {lines[-1]}")
            session.check_active()
            if attempt == 1:
                other = "aus" if ending == AUTOPLAY else "ein"
                say(f"Zum Vergleich: Schalte in der Spotify-App des Kindes Autoplay {other}")
                say("(Einstellungen, Wiedergabe).")
                if not confirm("Autoplay umgestellt? Dann wird das Ende noch einmal aufgezeichnet."):
                    break
    lines.append(f"{recording.count} Meldungen aufgezeichnet in {recording.path}")
    if AUTOPLAY not in endings:
        return Result(UNCLEAR, [*lines, "Autoplay wurde nicht beobachtet."])
    return Result(PASS, lines)


AUTOPLAY = "Autoplay spielt andere Musik weiter"
NOTHING = "Soloist meldet nichts Neues"


class Recording:
    """Soloist's events, one per line: what the simulated Soloist is checked against."""

    def __init__(self, path: Path):
        self.path = path
        self.count = 0
        self._anonymise = Anonymiser()
        write_private(path, "")

    def section(self, session: Session, name: str) -> "_Section":
        return _Section(self, session, name)

    def write(self, name: str, began: float, events: list[tuple[float, dict]]) -> None:
        with open(self.path, "a") as file:
            for at, event in events:
                line = {"abschnitt": name, "ms": round((at - began) * 1000), "event": self._anonymise(event)}
                file.write(json.dumps(line, ensure_ascii=False) + "\n")
        self.count += len(events)


class _Section:
    def __init__(self, recording: Recording, session: Session, name: str):
        self._recording, self._session, self._name = recording, session, name

    def __enter__(self) -> None:
        self._first = len(self._session.client.events)
        self._began = time.monotonic()

    def __exit__(self, *_) -> None:
        self._recording.write(self._name, self._began, self._session.client.events[self._first :])


def _what_comes(session: Session, seconds: float) -> str:
    meter = session.meter
    frames, began = meter.frames, time.monotonic()
    time.sleep(seconds)
    if meter.last_sound > began:
        return "der Ton läuft weiter"
    return "Soloist schickt Stille" if meter.frames - frames > RATE * seconds / 4 else "es kommen keine Daten"


def _end_of_context(session: Session, context: str, total: int) -> str:
    client = session.client
    session.start(context, total - 1)
    duration_ms = client.item.get("decorations", {}).get("playback", {}).get("duration_ms") or 0
    left_s = min(12, duration_ms / 1000)
    session.start(context, total - 1, int(duration_ms - left_s * 1000))
    began = time.monotonic()

    def ending() -> str | None:
        if client.first("track_changed", began + 0.5):
            foreign = client.source == "autoplay" or client.context != session.context
            return AUTOPLAY if foreign else "ein weiterer Track"
        if client.status in ("paused", "idle"):
            return f"Soloist hält an („{client.status}“)"
        return None

    found = client.wait(ending, left_s + 20) or NOTHING
    time.sleep(5)  # what follows belongs to the recording
    return found


# --- 6 ------------------------------------------------------------------------


def dauer(setup: Setup) -> Result:
    context = setup.context("playlist")
    trial = setup.minutes < 60
    say(f"Jetzt werden {setup.minutes} Minuten Ton gemessen{' (Probelauf)' if trial else ''}.")
    say("Es wird kein Ton gespeichert.")
    say("Lass das Fenster offen und benutze das Spotify-Konto des Kindes so lange nicht.")
    load, restarts = system.Load(), 0
    wanted = setup.minutes * 60
    with setup.session() as session:
        client, meter = session.client, session.meter
        if not session.start(context)[1]:
            return Result(FAIL, ["Die Playlist startet nicht."])
        began, before = time.monotonic(), meter.frames
        # Stalls take time as well; without sound this must end some day.
        deadline = began + 2 * wanted + 60
        told = 0
        rescued = began
        while (heard := (meter.frames - before) / RATE) < wanted and time.monotonic() < deadline:
            time.sleep(0.5)
            now = time.monotonic()
            session.check_active()
            load.sample()
            if int(heard // 60) > told:
                told = int(heard // 60)
                say(f"  {told} von {setup.minutes} Minuten")
            if (ended := _ended(session)) is not None:
                client.note_restart(ended - 0.5)
                session.start(context)
                restarts += 1
                rescued = time.monotonic()
            elif now - max(meter.last_sound, rescued) > STUCK_S:
                rescued = now
                client.send("play")
                if meter.wait_for_sound(now, 5) is None:
                    session.start(context)
                    rescued = time.monotonic()
        took = time.monotonic() - began
        verdict = session.verdict()
    lines = [
        f"{number(heard / 60)} Minuten Ton in {number(took / 60)} Minuten gemessen (Lesetempo {number(setup.pace, 2)}).",
        f"Aussetzer: {len(verdict.gaps)}{_places(verdict.gaps, began)}",
        f"Hänger (kein Ton oder Halt ohne Grund): {len(verdict.stalls)}{_places(verdict.stalls, began)}",
        f"Unklare leise Stellen: {len(verdict.unclear)}{_places(verdict.unclear, began)}",
    ]
    if verdict.changes:
        lines.append(f"Stille bei Trackwechseln: höchstens {number(max(verdict.changes), 2)} s")
    if restarts:
        lines.append(f"Die Playlist war {restarts}-mal zu Ende und wurde neu gestartet.")
    if load.percent:
        warm = f", höchstens {number(load.warmest, 0)} °C" if load.warmest else ""
        mean, most = number(statistics.mean(load.percent), 0), number(max(load.percent), 0)
        lines.append(f"Prozessor: im Mittel {mean} %, höchstens {most} %{warm}")
    if trial:
        lines.append("Probelauf: zählt nicht als bestanden. Verlangt ist eine ganze Stunde.")
    if verdict.gaps or verdict.stalls or heard < wanted:
        if setup.pace > 1:
            lines.append("Zum Vergleich mit normalem Tempo wiederholen: --test dauer --tempo 1.0")
        return Result(FAIL, lines)
    if trial:
        return Result(TRIAL, lines)
    return Result(UNCLEAR if verdict.unclear else PASS, lines)


def _ended(session: Session) -> float | None:
    """When the Context ended: Autoplay took over, or Soloist halted after the last Track."""
    client = session.client
    last_change = client.timeline[-1][0]
    if client.source == "autoplay" or client.context != session.context:
        return next((at for at, kind, _ in reversed(client.timeline) if kind == "track"), last_change)
    if client.status in ("paused", "idle") and not session.more_tracks():
        return last_change
    return None


def _places(stretches: list, began: float) -> str:
    if not stretches:
        return ""
    shown = ", ".join(
        f"nach {clock(max(0, stretch.began - began))} ({number(stretch.seconds)} s)" for stretch in stretches[:10]
    )
    return f": {shown}{' …' if len(stretches) > 10 else ''}"


CHECKS: dict[str, Callable[[Setup], Result]] = {
    "kopplung": kopplung,
    "start": start,
    "uebergang": uebergang,
    "weiter": weiter,
    "ereignisse": ereignisse,
    "dauer": dauer,
}


def run(name: str, setup: Setup) -> Result:
    try:
        return CHECKS[name](setup)
    except TakenOver as taken:
        return Result(UNCLEAR, [f"{taken} Bitte wiederholen."])
    except SoloistGone as gone:
        return Result(FAIL, [str(gone)])
