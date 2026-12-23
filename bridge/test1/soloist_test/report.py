"""The results of the single tests and the report made of them."""

import json
import time
from dataclasses import asdict, dataclass, field
from pathlib import Path

from .privacy import read_json, write_private

PASS = "bestanden"
FAIL = "NICHT bestanden"
UNCLEAR = "unklar"
TRIAL = "nur Probelauf"

TITLES = {
    "kopplung": "Kopplung und Neustart",
    "start": "Playlist, Album und Podcast starten",
    "uebergang": "Übergang zum nächsten Track",
    "weiter": "20-mal weiter",
    "ereignisse": "Meldungen aufzeichnen",
    "dauer": "Eine Stunde Ton",
}


@dataclass
class Result:
    status: str
    lines: list[str] = field(default_factory=list)
    when: str = field(default_factory=lambda: time.strftime("%d.%m.%Y %H:%M"))


class Report:
    def __init__(self, store: Path):
        self._store = store
        self.results = {name: Result(**result) for name, result in read_json(store, {}).items()}

    def add(self, name: str, result: Result) -> None:
        self.results[name] = result
        write_private(self._store, json.dumps({key: asdict(value) for key, value in self.results.items()}))

    def text(self, surroundings: list[str], rehearsal: bool) -> str:
        statuses = [self.results[name].status if name in self.results else None for name in TITLES]
        if FAIL in statuses:
            overall = "NICHT BESTANDEN"
        elif all(status == PASS for status in statuses):
            overall = "BESTANDEN"
        else:
            overall = "NOCH NICHT VOLLSTÄNDIG"
        lines = ["Test 1: Soloist auf dem Raspberry Pi", *surroundings, ""]
        if rehearsal:
            lines[1:1] = ["GENERALPROBE mit simuliertem Soloist. Sagt nichts über das echte aus."]
        for number, (name, title) in enumerate(TITLES.items(), 1):
            result = self.results.get(name)
            lines.append(f"{number}. {title}: {result.status if result else 'nicht durchgeführt'}")
            if result:
                lines += [f"     {line}" for line in (f"({result.when})", *result.lines)]
        return "\n".join([*lines, "", f"ERGEBNIS: {overall}", ""])
