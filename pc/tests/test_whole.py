"""From a report on the AI port to the bytes on the wire, with a pretend board."""

import queue
import time
import urllib.request
from collections.abc import Callable
from pathlib import Path

from fakes import Board
from test_app import Actions, Stats_, Watched
from test_audio import Endpoint

import app
from ai_status import AiStatus
from audio import AudioController
from config import Source
from flags import Flags


def test_a_report_travels_to_the_board_and_a_tap_comes_back(tmp_path: Path) -> None:
    board, events = Board(), queue.SimpleQueue[app.Event]()
    pages: list[str] = []
    source = Source("agent", "Coding agent", url="http://localhost:3000")
    ai = AiStatus((source,), 0, browse=pages.append)
    backend = Watched(Endpoint("mic", "capture"), Endpoint("spk", "render"))
    deck = app.App(
        board.link,
        backend,
        AudioController(backend, tmp_path / "a.json"),
        Actions(),
        Stats_(),
        ai,
        events,
        board.clock,
        flags=Flags(tmp_path / "cleared.json"),
    )
    seen: list[dict[str, object]] = []

    def until(found: Callable[[dict[str, object]], bool]) -> dict[str, object]:
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            deck.step()
            seen.extend(board.received())
            for message in seen:
                if found(message):
                    return message
            time.sleep(0.01)
        raise AssertionError([m["t"] for m in seen])

    def report(state: str) -> None:
        body = f'{{"id":"agent","state":"{state}"}}'.encode()
        request = urllib.request.Request(
            f"http://127.0.0.1:{ai.port}/ai", body, {"Content-Type": "application/json"}
        )
        assert urllib.request.urlopen(request, timeout=5).status == 200

    deck.start()
    try:
        deck.step()
        board.says({"t": "hello", "v": 1})
        until(lambda m: m["t"] == "ai" and m["n"] == 1)
        report("working")
        until(lambda m: m["t"] == "ai" and m["n"] and m["s"][0][2] == "work")  # type: ignore[index]
        report("ready")
        until(lambda m: m["t"] == "ai" and m["n"] and m["s"][0][2] == "done")  # type: ignore[index]
        assert not [m for m in seen if m["t"] in ("note", "alert")]  # ready is quiet
        report("needs_you")
        alert = until(lambda m: m["t"] == "alert")
        assert alert["name"] == "Coding agent" and alert["opens"] is True
        seen.clear()
        board.says({"t": "ack", "id": alert["id"]}, {"t": "open", "id": alert["id"]})
        until(lambda m: m["t"] == "ai" and m["s"][0][-1] == 1)  # type: ignore[index]
        report("working")
        until(lambda m: m["t"] == "ai" and m["s"][0][2:3] == ["work"])  # type: ignore[index]
        assert pages == ["http://localhost:3000"]
    finally:
        deck.stop()
