"""The Pairing Code: generated once by the bridge, entered by a Parent in the Web App."""

import os
import secrets
from pathlib import Path

# 32 characters that cannot be mistaken for each other (no I, O, 0, 1), so
# each carries 5 bits: 60 bits in all.
ALPHABET = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"
LENGTH = 12


class DamagedCode(Exception):
    pass


def load_or_create(state_dir: Path) -> tuple[str, bool]:
    """The code in its normal form (no dashes), and whether it was created just now."""
    path = state_dir / "pairing-code"
    if not path.exists():
        state_dir.mkdir(mode=0o700, parents=True, exist_ok=True)
        code = "".join(secrets.choice(ALPHABET) for _ in range(LENGTH))
        # Complete or not there at all, also after a power cut. link() rather
        # than replace(): if another process was faster, its code stays.
        draft = state_dir / f".pairing-code-{os.getpid()}"
        with open(draft, "w", opener=lambda name, flags: os.open(name, flags, 0o600)) as file:
            file.write(code + "\n")
            file.flush()
            os.fsync(file.fileno())
        try:
            os.link(draft, path)
            return code, True
        except FileExistsError:
            pass
        finally:
            draft.unlink()
    code = path.read_text().strip()
    if len(code) != LENGTH or any(character not in ALPHABET for character in code):
        raise DamagedCode(f"{path} does not hold a Pairing Code; delete it to get a new one and pair the box again")
    return code, False


def for_people(code: str) -> str:
    """ABCD-EFGH-2345"""
    return "-".join(code[i : i + 4] for i in range(0, LENGTH, 4))
