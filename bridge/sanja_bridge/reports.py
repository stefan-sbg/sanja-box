"""What the box reports about its playback, for the log."""

import logging

log = logging.getLogger(__name__)

_FIELDS = ("heardMs", "bufferedMs", "lowestMs", "dropouts", "silentMs", "signal")


class Reports:
    def __init__(self):
        self._dropouts = 0  # as last reported; the box counts from its start

    def log(self, message: dict) -> None:
        values = [message.get(field) for field in _FIELDS]
        if any(type(value) is not int for value in values):
            return
        heard_ms, buffered_ms, lowest_ms, dropouts, silent_ms, signal = values
        text = (
            f"box: heard {heard_ms // 60000}:{heard_ms // 1000 % 60:02} min, "
            f"buffer {buffered_ms} ms (lowest {lowest_ms} ms), signal {signal} dBm, "
            f"{dropouts} dropouts ({silent_ms} ms) since the box started"
        )
        known = self._dropouts if dropouts >= self._dropouts else 0  # fewer: it was restarted
        self._dropouts = dropouts
        if dropouts > known:
            log.warning("DROPOUT, %s", text)
        else:
            log.info("%s", text)
