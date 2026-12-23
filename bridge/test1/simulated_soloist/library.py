"""What the simulated Spotify has to play. Made up; the names say what they are."""

from dataclasses import dataclass


@dataclass(frozen=True)
class Track:
    uri: str
    name: str
    duration_ms: int

    @property
    def kind(self) -> str:
        return self.uri.split(":")[1]


def _id(name: str) -> str:
    return name.ljust(22, "0")


def _context(kind: str, name: str, tracks: int, track_kind: str, duration_ms: int) -> tuple[str, list[Track]]:
    return f"spotify:{kind}:{_id(name)}", [
        Track(f"spotify:{track_kind}:{_id(f'{name}{number}x')}", f"{name} {number}", duration_ms)
        for number in range(1, tracks + 1)
    ]


PLAYLIST, _playlist = _context("playlist", "Playlist", 25, "track", 40_000)
ALBUM, _album = _context("album", "Album", 4, "track", 40_000)
SHOW, _show = _context("show", "Show", 3, "episode", 60_000)
_, AUTOPLAY = _context("playlist", "Autoplay", 5, "track", 40_000)

LIBRARY: dict[str, list[Track]] = {PLAYLIST: _playlist, ALBUM: _album, SHOW: _show}
