"""Slows down guessing the Pairing Code, per address."""

FIRST_WAIT_S = 1
LONGEST_WAIT_S = 60
FORGET_AFTER_S = 120
MAX_ADDRESSES = 1000  # so that made-up addresses cannot fill the memory


class Attempts:
    def __init__(self) -> None:
        self._wrong: dict[str, tuple[int, float]] = {}  # address -> how many in a row, when the last; oldest first

    def wait_s(self, address: str, now: float) -> float:
        """How long the address has to wait before its next attempt counts; 0 if it need not."""
        count, last = self._wrong.get(address, (0, 0.0))
        if count == 0:
            return 0
        return max(0.0, last + min(FIRST_WAIT_S * 2 ** (count - 1), LONGEST_WAIT_S) - now)

    def wrong(self, address: str, now: float) -> None:
        self._wrong = {a: (n, last) for a, (n, last) in self._wrong.items() if now - last < FORGET_AFTER_S}
        count, _ = self._wrong.pop(address, (0, 0.0))
        self._wrong[address] = (count + 1, now)
        if len(self._wrong) > MAX_ADDRESSES:
            del self._wrong[next(iter(self._wrong))]

    def right(self, address: str) -> None:
        self._wrong.pop(address, None)
