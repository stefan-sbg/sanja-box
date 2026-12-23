"""How long the installed build of Soloist still runs: 90 days from its build date.

Taken from what "soloist --version" said when the build was installed, because
an expired Soloist does not run and so cannot tell. Its format is documented
nowhere. The issues of spotify/soloist show several, for example:

    soloist 2.0.0.5 build 1796407327 (20261204) (g9ed23c064a) (linux/aarch64)
    Spotify Soloist 2.0.0.36, build 1797508876 (g9ed23c064a, Windows x86_64)
"""

import math
import re
from datetime import UTC, datetime, timedelta
from pathlib import Path

LIFETIME = timedelta(days=90)
SOLOIST_EXISTS_SINCE = datetime(2026, 1, 1, tzinfo=UTC)
# A number of its own, not a part of a version or a commit.
NUMBER = r"(?<![\w.-]){}(?![\w.-])"
SECONDS = re.compile(NUMBER.format(r"(\d{10})"))
DATE = re.compile(NUMBER.format(r"(\d{4})(-?)(\d\d)\2(\d\d)"))
TOLERANCE = timedelta(days=2)  # time zones, and a date that is not of the same minute


def build_date(version: str) -> datetime | None:
    """None if the version does not say it clearly: better no warning than a wrong one."""
    seconds = [datetime.fromtimestamp(int(match[1]), UTC) for match in SECONDS.finditer(version)]
    dates = []
    for match in DATE.finditer(version):
        try:
            dates.append(datetime(int(match[1]), int(match[3]), int(match[4]), tzinfo=UTC))
        except ValueError:
            pass  # not a date
    found = seconds + dates
    if not found or min(found) < SOLOIST_EXISTS_SINCE or max(found) - min(found) > TOLERANCE:
        return None
    # Only a date: count from the end of that day, or it would seem expired too early.
    return seconds[0] if seconds else dates[0] + timedelta(days=1)


def days_left(version: str, now: datetime) -> int | None:
    """0 once it has expired; None if unknown."""
    built = build_date(version)
    if built is None or built - now > TOLERANCE:  # or the clock is wrong
        return None
    return min(max(math.ceil((built + LIFETIME - now) / timedelta(days=1)), 0), LIFETIME.days)


def installed_days_left(root: Path, now: datetime | None = None) -> int | None:
    """root: where soloist_builds keeps the builds."""
    try:
        version = (root / "current" / "VERSION").read_text(errors="replace")
    except OSError:
        return None
    return days_left(version, now or datetime.now(UTC))
