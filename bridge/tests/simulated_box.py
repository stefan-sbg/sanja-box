"""A simulated box: the box's end of the link, written against docs/bridge-link.md.

It deliberately shares no code with sanja_bridge, so a mistake in the format
cannot cancel itself out.
"""

import asyncio
import hashlib
import hmac
import json
import os
import struct

HELLO, CHALLENGE, PROOF, WELCOME, REFUSED, HEARTBEAT, CONTROL = 1, 2, 3, 4, 5, 0x10, 0x11
SOUND, MARKER, CREDIT = 0x20, 0x21, 0x22
PATIENCE_S = 5


class Refused(Exception):
    def __init__(self, payload: bytes):
        self.version, self.reason, self.retry_after_s = struct.unpack(">4xBBH", payload)
        super().__init__(f"reason {self.reason}, wait {self.retry_after_s} s")


class Heard:
    def __init__(self):
        self.sound = b""
        self.streams: set[int] = set()
        self.markers: list[tuple[int, dict]] = []  # with the number of bytes of sound before each


class SimulatedBox:
    def __init__(self, port: int, code: str, version: int = 1):
        self._port = port
        self._code = code.encode()
        self._version = bytes([version])

    async def open(self) -> "SimulatedBox":
        """Only the TCP connection, without the handshake."""
        self.reader, self.writer = await asyncio.open_connection("127.0.0.1", self._port)
        return self

    async def say_hello(self) -> None:
        """Up to the point where the bridge waits for the proof."""
        self._nonce = os.urandom(32)
        self.send(HELLO, b"SNJB" + self._version + self._nonce)
        payload = await self._expect(CHALLENGE)
        assert payload[:5] == b"SNJB\x01" and len(payload) == 37, payload
        self._bridge_nonce = payload[5:]

    async def prove(self) -> None:
        self.send(PROOF, self._mac(b"sanja-bridge-link box"))
        assert await self._expect(WELCOME) == self._mac(b"sanja-bridge-link bridge")

    async def connect(self) -> "SimulatedBox":
        await self.open()
        await self.say_hello()
        await self.prove()
        return self

    def send(self, type: int, payload: bytes = b"", stream: int = 0) -> None:
        self.writer.write(struct.pack(">BBHI", type, 0, len(payload), stream) + payload)

    def ask(self, stream: int, **message) -> None:
        """A control message about a stream."""
        self.send(CONTROL, json.dumps(message).encode(), stream)

    def credit(self, stream: int, bytes: int) -> None:
        self.send(CREDIT, struct.pack(">I", bytes), stream)

    async def receive_in_stream(self) -> tuple[int, int, bytes]:
        """The next frame: type, stream number, payload."""
        async with asyncio.timeout(PATIENCE_S):
            type, _, length, stream = struct.unpack(">BBHI", await self.reader.readexactly(8))
            return type, stream, await self.reader.readexactly(length)

    async def receive(self) -> tuple[int, bytes]:
        type, _, payload = await self.receive_in_stream()
        return type, payload

    async def hear(self, bytes: int | None = None) -> "Heard":
        """Sound and markers, until that many bytes of sound or the end marker have come."""
        heard = Heard()
        while bytes is None or len(heard.sound) < bytes:
            type, stream, payload = await self.receive_in_stream()
            if type not in (SOUND, MARKER):
                continue
            heard.streams.add(stream)
            if type == SOUND:
                heard.sound += payload
                continue
            marker = json.loads(payload)
            heard.markers.append((len(heard.sound), marker))
            if marker["type"] == "end":
                break
        return heard

    async def silence(self, seconds: float) -> None:
        """Fails if sound or a marker comes within that time."""
        try:
            async with asyncio.timeout(seconds):
                while True:
                    type, stream, _ = await self.receive_in_stream()
                    assert type not in (SOUND, MARKER), f"frame {type} of stream {stream}"
        except TimeoutError:
            pass

    async def control(self) -> dict:
        """The next control message."""
        while True:
            type, payload = await self.receive()
            if type == CONTROL:
                return json.loads(payload)

    async def control_in_stream(self) -> tuple[int, dict]:
        while True:
            type, stream, payload = await self.receive_in_stream()
            if type == CONTROL:
                return stream, json.loads(payload)

    async def closed(self) -> None:
        """Returns once the bridge has closed the connection."""
        try:
            async with asyncio.timeout(PATIENCE_S):
                while await self.reader.read(4096):
                    pass
        except ConnectionError:
            pass

    def close(self) -> None:
        self.writer.close()

    async def _expect(self, wanted: int) -> bytes:
        type, payload = await self.receive()
        if type == REFUSED:
            raise Refused(payload)
        assert type == wanted, f"expected frame {wanted}, got {type}"
        return payload

    def _mac(self, label: bytes) -> bytes:
        return hmac.new(self._code, label + b"\x01" + self._nonce + self._bridge_nonce, hashlib.sha256).digest()
