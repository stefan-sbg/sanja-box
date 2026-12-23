"""The builds of Soloist on the bridge: python3 -m sanja_bridge.soloist_builds

Each build has a directory of its own below the root, and a link says which one
is in use, so a new build takes over at once or not at all:

    builds/<id>/soloist   what Spotify's archive holds, and VERSION
    current -> builds/<id>
    previous -> builds/<id>   the one before, to fall back to

Runs as root: Soloist itself must not be able to change its program. Soloist is
never redistributed, so each bridge downloads it from Spotify.
"""

import argparse
import hashlib
import os
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

ARCHITECTURES = {"aarch64": "arm64", "x86_64": "x86_64"}
EXPIRED = 10  # Soloist's exit code 90 days after the build date
START_S = 30


class BuildError(Exception):
    pass


def official_url(machine: str) -> str:
    if machine not in ARCHITECTURES:
        raise BuildError(f"no Soloist for {machine}")
    return f"https://soloist-builds.spotifycdn.com/soloist_release_{ARCHITECTURES[machine]}.tar.gz"


def download(url: str, path: Path) -> None:
    """HTTPS only, also after a redirect: the archives are not signed (spotify/soloist#31)."""
    command = ["curl", "--proto", "=https", "--proto-redir", "=https", "--fail", "--location", "--silent",
               "--show-error", "--connect-timeout", "20", "--max-time", "900", "--retry", "2",
               "--output", str(path), url]  # fmt: skip
    result = subprocess.run(command, capture_output=True, text=True)
    if result.returncode != 0:
        raise BuildError(f"cannot download Soloist: {result.stderr.strip()}")


def account_of(user: str | None) -> dict:
    """For subprocess.run: as this user, or as the caller."""
    return {"user": user, "group": user, "extra_groups": []} if user else {}


class Builds:
    def __init__(self, root: Path, user: str | None = None):
        """user: who runs the builds, if not the caller."""
        self._root = root
        self._user = user

    def add(self, archive: Path) -> str:
        """Unpacks a build and checks that it starts. It is not in use yet."""
        builds = self._root / "builds"
        builds.mkdir(mode=0o755, parents=True, exist_ok=True)
        for leftover in builds.glob(".new-*"):  # of an attempt that was cut off
            shutil.rmtree(leftover)
        with open(archive, "rb") as file:
            build = hashlib.file_digest(file, "sha256").hexdigest()[:16]
        target = builds / build
        if target.exists():
            try:
                self._check(target)
                return build
            except BuildError:
                pass  # damaged: unpack it again
        draft = Path(tempfile.mkdtemp(prefix=".new-", dir=builds))
        try:
            draft.chmod(0o755)
            try:
                with tarfile.open(archive) as tar:
                    tar.extractall(draft, filter="data")
            except (tarfile.TarError, OSError, EOFError) as error:
                raise BuildError(f"the archive is damaged: {error}") from error
            program = draft / "soloist"
            if program.is_symlink() or not program.is_file():
                raise BuildError("the archive does not contain Soloist")
            program.chmod(0o755)
            (draft / "VERSION").write_text(self._check(draft))
            if target.exists():
                shutil.rmtree(target)
            os.sync()  # complete on the SD card before anything refers to it
            draft.rename(target)
        except BaseException:
            shutil.rmtree(draft, ignore_errors=True)
            raise
        return build

    def use(self, build: str) -> None:
        """Puts a build in use from Soloist's next start on, and removes those no longer needed."""
        former = self._linked("current")
        if former != build:
            if former and (self._root / "builds" / former).is_dir():
                self._link("previous", former)
            self._link("current", build)
        self._keep_only({build, self._linked("previous")})

    def use_only(self, build: str) -> None:
        """Goes back to a build for good: nothing else is worth falling back to."""
        self._link("current", build)
        (self._root / "previous").unlink(missing_ok=True)
        self._keep_only({build})

    def current(self) -> str | None:
        return self._linked("current")

    def _keep_only(self, needed: set[str | None]) -> None:
        for path in (self._root / "builds").iterdir():
            if path.name not in needed:
                shutil.rmtree(path)

    def _linked(self, name: str) -> str | None:
        link = self._root / name
        return link.readlink().name if link.is_symlink() else None

    def _link(self, name: str, build: str) -> None:
        draft = self._root / f".{name}"
        draft.unlink(missing_ok=True)
        draft.symlink_to(Path("builds") / build)
        draft.replace(self._root / name)

    def _check(self, directory: Path) -> str:
        """What the build says about its version."""
        try:
            result = subprocess.run(
                [directory / "soloist", "--version"],
                stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace", timeout=START_S,
                cwd="/", env={"PATH": "/usr/bin:/bin"}, **account_of(self._user),
            )  # fmt: skip
        except (OSError, subprocess.TimeoutExpired) as error:
            raise BuildError(f"Soloist does not start: {error}") from error
        if result.returncode == EXPIRED:
            raise BuildError("this build of Soloist has expired")
        if result.returncode != 0:
            raise BuildError(f"Soloist does not start ({result.returncode}): {result.stderr.strip()}")
        return result.stdout


def main() -> None:
    parser = argparse.ArgumentParser(description="Install the newest Soloist, unless it is in use already")
    parser.add_argument("--root", type=Path, required=True, help="where the builds are kept")
    parser.add_argument("--user", help="the user who runs Soloist (default: the caller)")
    parser.add_argument("--archive", type=Path, help="a downloaded archive (default: download it from Spotify)")
    arguments = parser.parse_args()
    try:
        builds = Builds(arguments.root, arguments.user)
        with tempfile.TemporaryDirectory() as temporary:
            archive = arguments.archive
            if not archive:
                archive = Path(temporary) / "soloist.tar.gz"
                download(official_url(platform.machine()), archive)
            builds.use(builds.add(archive))
    except (BuildError, OSError) as error:
        sys.exit(str(error))


if __name__ == "__main__":
    main()
