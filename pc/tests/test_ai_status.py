import http.client
import json
import socket
from collections.abc import Iterator
from typing import Any

import pytest
from fakes import Clock

from ai_status import STATES, AiStatus
from config import Source
from provider import Session

SOURCES = (Source("chat", "Chat", "model", "http://localhost:3000"), Source("code", "Code"))


class Seen:
    """An AiStatus and all it told the app."""

    def __init__(self) -> None:
        self.clock = Clock()
        self.pages: list[str] = []
        self.asks: list[Session] = []
        self.cleared: list[str] = []
        self.ai = AiStatus(SOURCES, 0, self.clock, self.pages.append)
        self.ai.on_need = self.asks.append
        self.ai.on_clear = self.cleared.append

    def states(self) -> list[str]:
        return [s.state for s in self.ai.sessions()]


@pytest.fixture
def seen() -> Iterator[Seen]:
    seen = Seen()
    seen.ai.start()
    yield seen
    seen.ai.stop()


def post(seen: Seen, body: Any, headers: dict[str, str] | None = None, path: str = "/ai") -> int:
    connection = http.client.HTTPConnection("127.0.0.1", seen.ai.port, timeout=5)
    data = body if isinstance(body, bytes) else json.dumps(body).encode()
    connection.request("POST", path, data, {"Content-Type": "application/json"} | (headers or {}))
    status = connection.getresponse().status
    connection.close()
    return status


def test_each_state_reaches_the_board(seen: Seen) -> None:
    for state, shown in STATES.items():
        assert post(seen, {"id": "chat", "state": state}) == 200
        assert seen.states() == [shown, "idle"]


def test_nothing_but_an_id_and_a_flag_is_taken(seen: Seen) -> None:
    good = {"id": "chat", "state": "ready"}
    assert post(seen, good | {"text": "the answer"}) == 400
    assert post(seen, {"id": "chat", "state": "Here is the answer"}) == 400
    assert post(seen, {"id": "chat", "state": ["ready"]}) == 400
    assert post(seen, {"id": "someone", "state": "ready"}) == 404
    assert post(seen, {"id": ["chat"], "state": "ready"}) == 404
    assert post(seen, b"{") == 400
    assert post(seen, b"[" * 200) == 400
    assert post(seen, b" " * 300) == 413
    assert post(seen, good, path="/") == 404
    assert seen.states() == ["idle", "idle"]


def test_web_pages_cannot_report(seen: Seen) -> None:
    good = {"id": "chat", "state": "ready"}
    assert post(seen, good, {"Origin": "https://example.com"}) == 403
    assert post(seen, good, {"Host": "example.com"}) == 403
    assert post(seen, good, {"Host": "127.0.0.1.example.com:80"}) == 403
    assert post(seen, good, {"Content-Type": "text/plain"}) == 415
    assert seen.states() == ["idle", "idle"]
    assert post(seen, good, {"Host": f"localhost:{seen.ai.port}"}) == 200


def test_it_listens_on_this_pc_only(seen: Seen) -> None:
    server = seen.ai._server
    assert server and server.server_address[0] == "127.0.0.1"


def test_a_taken_port_is_logged_and_not_shared(caplog: pytest.LogCaptureFixture) -> None:
    with socket.socket() as other:
        other.bind(("127.0.0.1", 0))
        other.listen()
        ai = AiStatus(SOURCES, other.getsockname()[1])
        ai.start()
        assert ai.port == 0 and "is taken" in caplog.text
        assert ai.lost().endswith("is taken, so no AI can report.") and len(ai.lost()) <= 60
        ai.stop()


def test_each_ask_has_its_own_alert_and_ends_with_the_state(seen: Seen) -> None:
    for _ in range(2):
        seen.ai.report("chat", "needs_you")
        seen.ai.report("chat", "needs_you")
        seen.ai.report("chat", "working")
    first, second = seen.asks
    assert first.id != second.id and first.row == second.row == seen.ai.sessions()[0].id
    assert first.name == "Chat" and first.opens and first.icon == "model"
    assert seen.cleared == [first.id, second.id]


def test_a_tap_opens_the_page_and_puts_down_what_has_ended(seen: Seen) -> None:
    row = seen.ai.sessions()[1].id
    for state, after in (("ready", "idle"), ("stopped", "idle"), ("working", "work")):
        seen.ai.report("code", state)
        seen.ai.open_session(row)
        assert seen.states()[1] == after
    assert seen.pages == []
    seen.ai.report("chat", "needs_you")
    seen.ai.open_session(seen.asks[0].id)
    assert seen.states()[0] == "need" and seen.pages == ["http://localhost:3000"]
    seen.ai.open_session("nobody")
