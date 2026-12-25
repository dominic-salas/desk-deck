"""A serial port and clock that never touch hardware."""

import json
from typing import Any

from link import Link


class Clock:
    def __init__(self) -> None:
        self.now = 100.0

    def __call__(self) -> float:
        return self.now


class PortInfo:
    def __init__(self, device: str, vid: int | None) -> None:
        self.device, self.vid = device, vid


class FakeSerial:
    def __init__(self) -> None:
        self.port: str | None = None
        self.baudrate = 0
        self.timeout: float | None = None
        self.write_timeout: float | None = None
        self._dtr = self._rts = True
        self.opened_with: tuple[bool, bool] | None = None
        self.closed = False
        self.broken = False
        self.busy = False
        self.incoming = b""
        self.written: list[bytes] = []

    @property
    def dtr(self) -> bool:
        return self._dtr

    @dtr.setter
    def dtr(self, value: bool) -> None:
        self._dtr = value

    @property
    def rts(self) -> bool:
        return self._rts

    @rts.setter
    def rts(self, value: bool) -> None:
        self._rts = value

    def open(self) -> None:
        if self.busy:
            raise OSError("in use")
        self.opened_with = (self._dtr, self._rts)

    def close(self) -> None:
        self.closed = True

    @property
    def in_waiting(self) -> int:
        if self.broken:
            raise OSError("unplugged")
        return len(self.incoming)

    def read(self, size: int) -> bytes:
        data, self.incoming = self.incoming[:size], self.incoming[size:]
        return data

    out_waiting = 0

    def write(self, data: bytes) -> int:
        if self.broken:
            raise OSError("unplugged")
        self.written.append(data)
        return len(data)


class Board:
    """A Link wired to fake ports, driven from the board's side."""

    def __init__(self, ports: list[PortInfo] | None = None) -> None:
        self.ports = [PortInfo("COM7", 0x1A86)] if ports is None else ports
        self.clock = Clock()
        self.serials: list[FakeSerial] = []
        self.busy = False
        self.link = Link(lambda: self.ports, self._make, self.clock)

    def _make(self) -> FakeSerial:
        serial = FakeSerial()
        serial.busy = self.busy
        self.serials.append(serial)
        return serial

    @property
    def serial(self) -> FakeSerial:
        return self.serials[-1]

    def says(self, *messages: dict[str, Any]) -> None:
        for message in messages:
            self.serial.incoming += json.dumps(message).encode() + b"\n"
        while self.serial.incoming:
            self.link.poll()

    def connect(self) -> None:
        self.link.poll()
        self.says({"t": "hello", "v": 1, "fw": "0.2.0", "panel": "ili9341"})

    def wait(self, seconds: float) -> None:
        self.clock.now += seconds
        self.link.poll()

    def received(self, kind: str | None = None) -> list[dict[str, Any]]:
        """Everything the PC has written since the last call."""
        lines = [json.loads(raw) for serial in self.serials for raw in serial.written]
        for serial in self.serials:
            serial.written.clear()
        return [m for m in lines if kind is None or m["t"] == kind]
