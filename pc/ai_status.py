"""The AI page: a flag for each AI, and nothing about what it says.

Anything on this PC may report a flag, as described in docs/AI.md. Only an id from
config.toml and one of STATES get in. There is no field for text, and a report with
anything else in it is refused, so output cannot reach the board by accident.
"""

import json
import logging
import threading
import time
import webbrowser
from collections.abc import Callable, Sequence
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any

from config import Source
from provider import Session

log = logging.getLogger("deskdeck.ai")

# What is reported, and the state it has on the board.
STATES = {
    "working": "work",
    "ready": "done",
    "needs_you": "need",
    "may_need_you": "maybe",
    "waiting": "wait",
    "stopped": "fail",
    "idle": "idle",
}
_CLOSED_BY_A_TAP = ("done", "fail", "maybe", "odd")  # what needs you ends only by itself
_LOOK_EVERY = 30.0  # seconds, for an AI that has gone silent
_MAX_BODY = 256
_ADDRESS = "127.0.0.1"  # this PC only


class AiStatus:
    """A StatusProvider fed by report()."""

    def __init__(
        self,
        sources: Sequence[Source],
        port: int = 0,
        clock: Callable[[], float] = time.time,
        browse: Callable[[str], object] = webbrowser.open,
        unsure_after: float = 0,
    ) -> None:
        self.on_change: Callable[[], None] | None = None
        self.on_need: Callable[[Session], None] | None = None
        self.on_clear: Callable[[str], None] | None = None
        self._sources = {source.id: source for source in sources}
        self._rows = {source.id: f"ai{n}" for n, source in enumerate(sources)}
        self._states = dict.fromkeys(self._sources, ("idle", 0.0))
        self._heard = dict.fromkeys(self._sources, 0.0)
        self._silent: set[str] = set()  # those last shown as "not sure"
        self._unsure_after = unsure_after  # seconds, 0 for never
        self._stopped = threading.Event()
        self._alerts: dict[str, str] = {}  # the open one of each AI
        self._asked = 0
        self._port = port
        self._clock = clock
        self._browse = browse
        self._lock = threading.RLock()
        self._server: _Server | None = None
        self._lost = ""

    @property
    def port(self) -> int:
        """Where it listens; 0 while it does not."""
        return self._server.server_port if self._server else 0

    def start(self) -> None:
        self._stopped.clear()
        if self._unsure_after:
            threading.Thread(
                target=self._listen_for_silence, name="ai-silence", daemon=True
            ).start()
        try:
            self._server = _Server((_ADDRESS, self._port), _Handler)
        except OSError:
            log.error("port %s is taken: no AI can report", self._port)
            self._lost = f"Port {self._port} is taken, so no AI can report."
            if self.on_change:
                self.on_change()
            return
        self._lost = ""
        self._server.status = self
        threading.Thread(target=self._server.serve_forever, name="ai-inbox", daemon=True).start()

    def stop(self) -> None:
        self._stopped.set()
        if self._server:
            self._server.shutdown()
            self._server.server_close()
            self._server = None

    def knows(self, source_id: str) -> bool:
        return source_id in self._sources

    def report(self, source_id: str, state: str) -> None:
        """Take a flag, one of STATES, from any thread. Saying it twice only shows that the AI
        is still there."""
        with self._lock:
            self._heard[source_id] = self._clock()
            self._set(source_id, STATES[state])
        self.look()

    def look(self) -> None:
        """Tell the app when an AI has gone silent, or is heard again."""
        with self._lock:
            silent = {source_id for source_id in self._sources if self._state(source_id) == "odd"}
            changed, self._silent = silent != self._silent, silent
        if changed and self.on_change:
            self.on_change()

    def _listen_for_silence(self) -> None:
        while not self._stopped.wait(_LOOK_EVERY):
            self.look()

    def _state(self, source_id: str) -> str:
        """The state to show. Work that nobody confirms for too long may have ended unsaid; a
        watched server says by itself when it ends."""
        state = self._states[source_id][0]
        silent = self._clock() - self._heard[source_id] >= self._unsure_after > 0
        if state == "work" and silent and not self._sources[source_id].server:
            return "odd"
        return state

    def _since(self, source_id: str) -> float:
        odd = self._state(source_id) == "odd"
        return self._heard[source_id] if odd else self._states[source_id][1]

    def _set(self, source_id: str, state: str) -> None:
        with self._lock:
            if self._states[source_id][0] == state:
                return
            self._states[source_id] = (state, self._clock())
            ended = self._alerts.pop(source_id, None)
            if ended and self.on_clear:
                self.on_clear(ended)
            if state == "need":
                self._asked += 1
                self._alerts[source_id] = f"q{self._asked % 1_000_000}"
                if self.on_need:
                    self.on_need(self._alert(source_id))
            if self.on_change:
                self.on_change()

    def _alert(self, source_id: str) -> Session:
        source = self._sources[source_id]
        return Session(
            self._alerts[source_id],
            source.name,
            "need",
            row=self._rows[source_id],
            since=self._states[source_id][1],
            asked=self._states[source_id][1],
            icon=source.icon,
            opens=bool(source.url),
        )

    def sessions(self) -> Sequence[Session]:
        with self._lock:
            return [
                Session(
                    self._rows[source.id],
                    source.name,
                    self._state(source.id),
                    since=self._since(source.id),
                    asked=self._states[source.id][1],
                    icon=source.icon,
                    opens=bool(source.url),
                )
                for source in self._sources.values()
            ]

    def lost(self) -> str:
        return self._lost

    def open_session(self, session_id: str) -> None:
        """A tap on a row or an alert: open its page, if it has one. What has ended is then seen."""
        with self._lock:
            found = [
                source
                for source in self._sources.values()
                if session_id in (self._rows[source.id], self._alerts.get(source.id))
            ]
            for source in found:
                if self._state(source.id) in _CLOSED_BY_A_TAP:
                    self._set(source.id, "idle")
        for source in found:
            if source.url:
                self._browse(source.url)


def local_host(header: str | None) -> bool:
    """Whether a Host header names this PC. A web page that points its own name here does not."""
    name = (header or "").rsplit(":", 1)[0] if not (header or "").endswith("]") else header
    return name in ("127.0.0.1", "localhost", "[::1]")


class _Server(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = False  # on Windows that would let a second program share the port
    status: AiStatus

    def handle_error(self, request: Any, client_address: Any) -> None:
        log.info("a report broke off")


class _Handler(BaseHTTPRequestHandler):
    server: _Server
    timeout = 5
    server_version = "desk-deck"
    sys_version = ""

    def do_GET(self) -> None:
        if self._from_here() and self._at_ai():
            self._answer(200, {"states": list(STATES)})

    def do_POST(self) -> None:
        if not (self._from_here() and self._at_ai()):
            return
        if self.headers.get_content_type() != "application/json":
            return self._answer(415, {"error": "send Content-Type: application/json"})
        length = self.headers.get("Content-Length", "")
        if not length.isdecimal() or int(length) > _MAX_BODY:
            return self._answer(413, {"error": f"send at most {_MAX_BODY} bytes, with a length"})
        try:
            report = json.loads(self.rfile.read(int(length)))
        except (ValueError, RecursionError):
            return self._answer(400, {"error": "not JSON"})
        if not isinstance(report, dict) or set(report) != {"id", "state"}:
            return self._answer(400, {"error": "send exactly id and state, and no text"})
        source_id, state = report["id"], report["state"]
        if not isinstance(state, str) or state not in STATES:
            return self._answer(400, {"error": "state is one of " + ", ".join(STATES)})
        if not isinstance(source_id, str) or not self.server.status.knows(source_id):
            return self._answer(404, {"error": "no such id in config.toml"})
        self.server.status.report(source_id, state)
        self._answer(200, {"ok": True})

    def _from_here(self) -> bool:
        """Programs on this PC may report; web pages open in a browser on it may not."""
        if local_host(self.headers.get("Host")) and "Origin" not in self.headers:
            return True
        self._answer(403, {"error": "not for web pages"})
        return False

    def _at_ai(self) -> bool:
        if self.path == "/ai":
            return True
        self._answer(404, {"error": "use /ai"})
        return False

    def _answer(self, status: int, body: dict[str, object]) -> None:
        data = json.dumps(body).encode() + b"\n"
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, format: str, *args: object) -> None:
        return None
