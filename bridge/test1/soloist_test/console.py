"""Talks to the Parent: plain German, one question at a time."""

import getpass
from collections.abc import Callable


def say(text: str = "") -> None:
    print(text, flush=True)


def ask(question: str, default: str = "") -> str:
    hint = f" [{default}]" if default else ""
    return input(f"{question}{hint} > ").strip() or default


def ask_until(question: str, understand: Callable[[str], object], complaint: str, default: str = ""):
    while True:
        value = understand(ask(question, default))
        if value is not None:
            return value
        say(complaint)


def confirm(question: str, default: bool = False) -> bool:
    answer = ask(f"{question} [{'J/n' if default else 'j/N'}]").lower()
    return default if not answer else answer in ("j", "ja")


def ask_secret(question: str) -> str:
    """The input is not shown and not kept anywhere."""
    return getpass.getpass(f"{question} > ").strip()
