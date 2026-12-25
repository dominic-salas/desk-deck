"""The serial link to the board, as described in PROTOCOL.md.

Single threaded: call poll() often. Nothing is sent but "hi" until the board
has answered "hello".
"""

import json
import logging
import time
from collections import deque
from collections.abc import Callable, Iterable
from dataclasses import dataclass
from typing import Any

import serial
from serial.tools import list_ports

log = logging.getLogger("deskdeck.link")

Message = dict[str, Any]

USB_IDS = {0x1A86, 0x10C4, 0x303A}
MAX_LINE = 2048
_HI_EVERY = 2.0
_HELLO_WITHIN = 10.0
_ACK_WITHIN = 1.0
_ALERT_SENDS = 4  # the first and three retries
_MAX_BACKOFF = 30.0
_LOOK_EVERY = 2.0  # for a board to be plugged in
_NOTE_EVERY = 6.0
_HOT_NOTE_EVERY = 12.0
_NOTES_HELD = 5
_SILENT_AFTER = 15.0  # the board sends "up" every 5 s
_BAUD = 115200  # as in firmware/src/main.cpp


def text(value: str, limit: int) -> str:
    """Printable ASCII and the degree sign, cut to length."""
    return "".join(c if " " <= c <= "~" or c == "\u00b0" else "?" for c in value)[:limit]


def encode(message: Message) -> bytes:
    line = json.dumps(message, separators=(",", ":"), ensure_ascii=False).encode() + b"\n"
    if len(line) > MAX_LINE:
        raise ValueError("message too long")
    return line


class _Lines:
    def __init__(self) -> None:
        self._buffer = b""
        self._overflow = False

    def feed(self, data: bytes) -> list[bytes]:
        *complete, self._buffer = (self._buffer + data).split(b"\n")
        lines = []
        for line in complete:
            if not self._overflow and len(line) < MAX_LINE:
                lines.append(line)
            self._overflow = False
        if len(self._buffer) >= MAX_LINE:
            self._buffer, self._overflow = b"", True
        return lines


@dataclass
class _Sent:
    message: Message
    at: float
    sends: int = 1


class Link:
    def __init__(
        self,
        ports: Callable[[], Iterable[Any]] = list_ports.comports,
        make_serial: Callable[[], Any] = serial.Serial,
        clock: Callable[[], float] = time.monotonic,
    ) -> None:
        self.on_message: Callable[[Message], None] = lambda message: None
        self.on_hello: Callable[[], None] = lambda: None
        self._ports = ports
        self._make_serial = make_serial
        self._clock = clock
        self._serial: Any = None
        self._ready = False
        self._failures = 0
        self._retry_at = 0.0
        self._opened_at = 0.0
        self._hi_at = 0.0
        self._heard_at = 0.0
        self._lines = _Lines()
        self._alerts: deque[Message] = deque()
        self._waiting: _Sent | None = None
        self._notes: list[Message] = []
        self._note_at = 0.0

    @property
    def connected(self) -> bool:
        return self._serial is not None

    @property
    def ready(self) -> bool:
        return self._ready

    def poll(self) -> None:
        if self._serial is None:
            if self._clock() >= self._retry_at:
                self._open()
            return
        try:
            data = self._serial.read(self._serial.in_waiting or 1)
        except OSError as error:
            self._drop(type(error).__name__)
            return
        for line in self._lines.feed(data):
            self._receive(line)
            if self._serial is None:
                return  # answering failed, so the rest belongs to a dead port
        now = self._clock()
        if self._ready and now - self._heard_at >= _SILENT_AFTER:
            self._drop("board silent")
        elif self._ready:
            self._retry_alert(now)
        elif self._serial is not None:
            if now - self._opened_at >= _HELLO_WITHIN:
                self._drop("no hello")
            elif now - self._hi_at >= _HI_EVERY:
                self._hi()

    def send(self, message: Message) -> bool:
        return self._ready and self._write(message)

    def alert(self, session_id: str, name: str, opens: bool = False) -> None:
        """Queue an alert. Ignored until hello, after which the caller resends."""
        if not self._ready:
            return
        self._unqueue(session_id)
        self._alerts.append(
            {"t": "alert", "id": session_id, "name": text(name, 24), "opens": opens}
        )
        self._next_alert()

    def note(
        self,
        name: str,
        line: str,
        hot: bool = False,
        icon: str = "",
        go: str = "",
        warn: bool = False,
        good: bool = False,
    ) -> None:
        """Hold a passing notice for send_notes(). Dropped until hello."""
        if not self._ready:
            return
        message: Message = {"t": "note", "name": text(name, 24), "line": text(line, 40)}
        if hot:
            message["hot"] = True
        if icon:
            message["icon"] = icon
        if go:
            message["go"] = go
        if warn:
            message["warn"] = True
        if good:
            message["good"] = True
        self._notes.append(message)
        if len(self._notes) > _NOTES_HELD:
            # Ordinary ones give way first, then the oldest.
            ordinary = (
                i for i, held in enumerate(self._notes) if not ("hot" in held or "warn" in held)
            )
            self._notes.pop(next(ordinary, 0))

    def send_notes(self) -> None:
        """Send the next notice if it is due. Call after everything more urgent."""
        now = self._clock()
        if not (self._ready and self._notes and not self._alerts and now >= self._note_at):
            return
        message = self._notes.pop(0)
        self._note_at = now + (_HOT_NOTE_EVERY if "hot" in message else _NOTE_EVERY)
        self._write(message)

    def dismiss(self, session_id: str) -> None:
        """Stop sending an alert that the user has answered."""
        self._unqueue(session_id)
        if self._waiting and self._waiting.message["id"] == session_id:
            self._waiting = None
            self._next_alert()

    def clear(self, session_id: str) -> bool:
        self.dismiss(session_id)
        return self.send({"t": "clear", "id": session_id})

    def close(self) -> None:
        if self._serial is not None:
            self._drop("closing")

    def _open(self) -> None:
        candidates = sorted(p.device for p in self._ports() if p.vid in USB_IDS)
        if not candidates:
            self._retry_at = self._clock() + _LOOK_EVERY
            self._failures = 0  # one that comes back is tried at once
            return
        device = candidates[self._failures % len(candidates)]
        port = self._make_serial()
        try:
            port.port = device
            port.baudrate = _BAUD
            port.timeout = 0.05
            port.write_timeout = 1.0
            # Set before opening, so that connecting does not reset the board.
            port.dtr = False
            port.rts = False
            port.open()
        except OSError as error:
            log.info("cannot open %s: %s", device, type(error).__name__)
            self._back_off()
            return
        log.info("opened %s", device)
        self._serial = port
        self._lines = _Lines()
        self._opened_at = self._clock()
        self._hi()

    def _hi(self) -> None:
        self._hi_at = self._clock()
        self._write({"t": "hi", "v": 1})

    def _write(self, message: Message) -> bool:
        if self._serial is None:
            return False
        try:
            self._serial.write(encode(message))
            return True
        except OSError as error:
            self._drop(type(error).__name__)
            return False

    def _drop(self, reason: str) -> None:
        log.info("link closed: %s", reason)
        try:
            self._serial.close()
        except OSError:
            pass
        self._serial = None
        self._reset()
        self._ready = False
        self._back_off()

    def _back_off(self) -> None:
        self._retry_at = self._clock() + min(2.0 ** min(self._failures, 5), _MAX_BACKOFF)
        self._failures += 1

    def _reset(self) -> None:
        self._alerts.clear()
        self._notes.clear()
        self._waiting = None

    def _receive(self, line: bytes) -> None:
        try:
            message = json.loads(line.decode())
        except (ValueError, RecursionError):
            return
        if not isinstance(message, dict):
            return
        self._heard_at = self._clock()
        kind = message.get("t")
        if kind == "hello":
            if message.get("v") != 1:
                log.warning("board speaks another protocol version")
                return
            self._ready = True
            self._failures = 0
            self._reset()
            self.on_hello()
        elif not self._ready:
            return
        elif kind == "ack":
            if self._waiting and message.get("id") == self._waiting.message["id"]:
                self._waiting = None
                self._next_alert()
        else:
            self.on_message(message)

    def _unqueue(self, session_id: str) -> None:
        self._alerts = deque(m for m in self._alerts if m["id"] != session_id)

    def _next_alert(self) -> None:
        if self._waiting is None and self._alerts:
            message = self._alerts.popleft()
            self._waiting = _Sent(message, self._clock())
            self._write(message)

    def _retry_alert(self, now: float) -> None:
        sent = self._waiting
        if sent is None or now - sent.at < _ACK_WITHIN:
            return
        if sent.sends >= _ALERT_SENDS:
            self._waiting = None
            self._next_alert()
            return
        sent.sends += 1
        sent.at = now
        self._write(sent.message)
