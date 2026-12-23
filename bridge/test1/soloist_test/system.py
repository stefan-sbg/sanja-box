"""The Raspberry Pi: is it the right one, what gets installed, how is it doing."""

import platform
import re
import subprocess
import time
from pathlib import Path

PACKAGES = ("pulseaudio", "python3-websockets")


def unsupported(os_release: str, machine: str, architecture: str, model: str) -> str | None:
    """Why the test cannot run here, in German; None if it can."""
    if not re.search(r'^VERSION_CODENAME="?trixie"?$', os_release, re.MULTILINE):
        return "Es braucht Raspberry Pi OS (64-bit) in der Version Trixie. Auf älteren läuft Soloist nicht."
    if not model.startswith("Raspberry Pi 5"):
        return f"Es braucht einen Raspberry Pi 5. Das hier ist: {model or 'kein Raspberry Pi'}."
    if machine != "aarch64" or architecture != "arm64":
        return "Es braucht die 64-bit-Version von Raspberry Pi OS. Hier läuft die 32-bit-Version."
    return None


def _read(path: str) -> str:
    try:
        return Path(path).read_text(errors="replace").strip("\0\n ")
    except OSError:
        return ""


def model() -> str:
    return _read("/proc/device-tree/model")


def check(rehearsal: bool) -> str | None:
    if rehearsal:  # any computer with Trixie will do
        return unsupported(_read("/etc/os-release"), "aarch64", "arm64", "Raspberry Pi 5")
    architecture = subprocess.run(["dpkg", "--print-architecture"], capture_output=True, text=True).stdout.strip()
    return unsupported(_read("/etc/os-release"), platform.machine(), architecture, model())


def is_active(unit: str) -> bool:
    asked = subprocess.run(["systemctl", "is-active", "--quiet", unit], stderr=subprocess.DEVNULL)
    return asked.returncode == 0


def description() -> str:
    name = re.search(r'^PRETTY_NAME="?([^"\n]*)', _read("/etc/os-release"), re.MULTILINE)
    return f"{model() or platform.machine()}, {name[1] if name else 'unbekanntes System'}"


def installed_packages() -> set[str]:
    listed = subprocess.run(
        ["dpkg-query", "-W", "-f", "${db:Status-Status} ${Package}\n"], capture_output=True, text=True, check=True
    ).stdout
    return {line.split()[1] for line in listed.splitlines() if line.startswith("installed ")}


def missing_packages() -> list[str]:
    installed = installed_packages()
    return [package for package in PACKAGES if package not in installed]


def install(packages: list[str]) -> list[str]:
    """Installs them; returns everything that is new because of it."""
    before = installed_packages()
    try:
        subprocess.run(["sudo", "apt-get", "update"], check=True)
        subprocess.run(["sudo", "apt-get", "install", "-y", "--no-install-recommends", *packages], check=True)
    finally:
        added = sorted(installed_packages() - before)
    return added


def remove(packages: list[str]) -> bool:
    """apt shows what goes and asks; nothing is removed behind the Parent's back."""
    present = sorted(set(packages) & installed_packages())
    return not present or subprocess.run(["sudo", "apt-get", "purge", *present]).returncode == 0


def network_warnings() -> list[str]:
    """Known reasons why Soloist stays invisible in the Spotify app."""
    listing = subprocess.run(["ip", "-4", "-o", "addr", "show", "up"], capture_output=True, text=True).stdout
    addresses = re.findall(r"^\d+: (\S+)\s+inet ([\d.]+)", listing, re.MULTILINE)
    outside = [(name, address) for name, address in addresses if name != "lo"]
    warnings = []
    if any(address.startswith("169.254.") for _, address in outside):
        warnings.append("Ein Netzwerkanschluss hat keine richtige Adresse (169.254...). Das stört Soloist.")
    if len({name for name, _ in outside}) > 1:
        warnings.append("Der Raspberry Pi ist mehrfach verbunden. Am besten nur Kabel oder nur WLAN benutzen.")
    return warnings


def discovery_port_taken() -> bool:
    """Whether something still holds UDP port 5353, which Soloist needs to be found."""
    lines = (_read("/proc/net/udp") + "\n" + _read("/proc/net/udp6")).splitlines()
    return any(re.match(r"\s*\d+: [0-9A-F]+:14E9 ", line) for line in lines)


class Load:
    """How busy the processor is, from sample to sample."""

    def __init__(self):
        self.percent: list[float] = []
        self.warmest = 0.0
        self._last = self._times()
        self._sampled = time.monotonic()

    @staticmethod
    def _times() -> tuple[int, int]:
        numbers = [int(number) for number in _read("/proc/stat").splitlines()[0].split()[1:9]]
        return sum(numbers), numbers[3] + numbers[4]

    def sample(self, every_s: float = 10) -> None:
        if time.monotonic() - self._sampled < every_s:
            return
        self._sampled = time.monotonic()
        total, idle = self._times()
        if total > self._last[0]:
            self.percent.append(100 * (1 - (idle - self._last[1]) / (total - self._last[0])))
        self._last = total, idle
        if (temperature := _read("/sys/class/thermal/thermal_zone0/temp")).isdigit():
            self.warmest = max(self.warmest, int(temperature) / 1000)
