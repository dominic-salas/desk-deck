import json
import logging
import queue
import subprocess
import sys
import threading
import time
import uuid
from collections.abc import Callable
from dataclasses import replace
from datetime import datetime
from pathlib import Path
from typing import Any

import pytest
from fakes import Board, Clock
from test_audio import Backend, Endpoint

import app
from audio import AudioController
from flags import Flags
from game_ready import Card, GameReady, Proc
from link import MAX_LINE, encode
from provider import GameProvider, GameReport, Session, StubGame, StubInfo, StubProvider
from stats import Stats


class Provider(StubProvider):
    def __init__(self) -> None:
        super().__init__()
        self.rows: list[Session] = []
        self.opened: list[str] = []
        self.broken = False
        self.running = False
        self.needing: set[str] = set()
        self.missing = ""

    def lost(self) -> str:
        return self.missing

    def start(self) -> None:
        self.running = True
        if self.broken:
            raise RuntimeError("SECRET-NAME")

    def stop(self) -> None:
        self.running = False

    def sessions(self) -> list[Session]:
        if self.broken:
            raise RuntimeError("SECRET-NAME")
        return self.rows

    def open_session(self, session_id: str) -> None:
        if self.broken:
            raise RuntimeError("SECRET-NAME")
        self.opened.append(session_id)

    def change(self, *rows: Session) -> None:
        self.rows = list(rows)
        assert self.on_change and self.on_need
        self.on_change()
        before, self.needing = self.needing, {s.id for s in rows if s.state == "need"}
        assert self.on_clear
        for ended in before - self.needing:
            self.on_clear(ended)
        for row in rows:
            if row.id in self.needing - before:
                self.on_need(row)


class Info(StubInfo):
    def note(self, name: str, line: str) -> None:
        assert self.on_note
        self.on_note(name, line, False)

    def __init__(self) -> None:
        super().__init__()
        self.items: list[tuple[str, str, int, str, str]] = []
        self.broken = False
        self.running = False
        self.openable: set[str] = set()
        self.opened: list[str] = []

    def opens(self, label: str) -> bool:
        return label in self.openable

    def open_row(self, label: str) -> None:
        self.opened.append(label)

    def start(self) -> None:
        self.running = True

    def stop(self) -> None:
        self.running = False

    def rows(self) -> list[tuple[str, str, int, str, str]]:
        if self.broken:
            raise RuntimeError("SECRET-INFO")
        return self.items

    def change(self, *items: tuple[str, str, int, str] | tuple[str, str, int, str, str]) -> None:
        self.items = [(*item[:4], item[4] if len(item) > 4 else "") for item in items]
        assert self.on_change
        self.on_change()


class Game(StubGame):
    def __init__(self) -> None:
        super().__init__()
        self.value = "unknown"
        self.broken = False
        self.running = False

    def start(self) -> None:
        self.running = True
        if self.broken:
            raise RuntimeError("SECRET-GAME")

    def stop(self) -> None:
        self.running = False

    def state(self) -> str:
        if self.broken:
            raise RuntimeError("SECRET-GAME")
        return self.value

    def change(self, value: str) -> None:
        self.value = value
        assert self.on_change
        self.on_change()


class Watched(Backend):
    rewatched = 0

    def rewatch(self) -> None:
        self.rewatched += 1


class Actions:
    def __init__(self) -> None:
        self.done: list[str] = []
        self.works = True

    def perform(self, key: str) -> bool:
        self.done.append(key)
        return self.works


class Stats_:
    temp: int | None = None

    def read(self) -> Stats:
        return Stats(23, self.temp, 58, 41)


class Inline:
    """Runs provider calls at once, so that tests need no threads."""

    def __init__(self, name: str) -> None:
        pass

    def submit(self, job: Callable[[], None]) -> None:
        job()

    def signal(self) -> None:
        pass

    def close(self, timeout: float) -> None:
        pass


class Rig:
    def __init__(
        self,
        tmp_path: Path,
        worker: Callable[[str], app.Runner] = Inline,
        game: GameProvider | None = None,
    ) -> None:
        self.board = Board()
        self.skew = 0.0
        self.off = -300
        self.stats = Stats_()
        self.game = Game()
        watched = game or self.game
        self.mic = Endpoint("mic", "capture")
        self.spk = Endpoint("spk", "render")
        self.backend = Watched(self.mic, self.spk)
        self.provider = Provider()
        self.actions = Actions()
        self.events: queue.SimpleQueue[app.Event] = queue.SimpleQueue()
        self.info = Info()
        self.app = app.App(
            self.board.link,
            self.backend,
            AudioController(self.backend, tmp_path / "a.json"),
            self.actions,
            self.stats,
            self.provider,
            self.events,
            self.board.clock,
            worker,
            self.info,
            game=watched,
            wall=self.wall,
            offset=lambda: self.off,
            flags=Flags(tmp_path / "cleared.json"),
        )

    def wall(self) -> float:
        return 1_798_156_700.0 + self.board.clock.now + self.skew

    def listed(self, *rows: Session) -> None:
        """Sessions the provider already has, with no new ask."""
        self.provider.rows = list(rows)
        assert self.provider.on_change
        self.provider.on_change()

    def connect(self) -> None:
        self.app.step()
        self.tell({"t": "hello", "v": 1})

    def tell(self, message: dict[str, object]) -> None:
        self.board.says(message)
        self.app.step()

    def after(self, seconds: float) -> list[dict[str, object]]:
        """What is sent once time has passed, with the board still talking."""
        self.board.clock.now += seconds
        self.tell({"t": "up"})
        return self.board.received()

    def step(self) -> list[dict[str, object]]:
        self.app.step()
        return self.board.received()


@pytest.fixture
def rig(tmp_path: Path) -> Rig:
    return Rig(tmp_path)


def need(n: int, state: str = "need") -> Session:
    return Session(f"s{n}", f"Name {n}", state)


def kinds(messages: list[dict[str, object]]) -> list[object]:
    return [m["t"] for m in messages]


def test_hello_sends_full_state(rig: Rig) -> None:
    rig.listed(need(1))
    rig.connect()
    sent = rig.board.received()
    assert kinds(sent) == ["hi", "time", "audio", "ai", "info", "game", "stats"]
    assert sent[1] == {"t": "time", "epoch": 1_798_156_800, "off": -300}
    assert sent[2] == {"t": "audio", "mic": False, "all": False, "vol": 50}
    assert sent[3] == {"t": "ai", "n": 1, "s": [["s1", "Name 1", "need", None, "", False]]}
    assert sent[4] == {"t": "info", "s": []}
    assert sent[5] == {"t": "game", "s": "unknown"}
    assert sent[6] == {"t": "stats", "cpu": 23, "temp": None, "ram": 58, "gpu": 41}


def test_stats_go_once_a_second(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    assert rig.step() == []
    rig.board.clock.now += 1
    assert kinds(rig.step()) == ["stats"]


def test_sessions_are_sorted_cut_to_sixteen_and_counted(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    states = ["idle", "done", "work", "fail", "need", "work", "idle", "idle", "wait"]
    states += ["idle"] * 8
    rig.provider.change(*(need(i, s) for i, s in enumerate(states)))
    (message,) = [m for m in rig.step() if m["t"] == "ai"]
    assert message["n"] == 17 and len(message["s"]) == 16
    first = [row[0] for row in message["s"]][:9]
    assert first == ["s4", "s8", "s3", "s2", "s5", "s1", "s0", "s6", "s7"]
    rig.provider.change(*rig.provider.rows)
    assert rig.step() == []


def test_why_projects_are_missing_is_sent_and_taken_back(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    rig.provider.missing = "Open the Ai app"
    rig.provider.change(need(1, "work"))
    (message,) = [m for m in rig.step() if m["t"] == "ai"]
    assert message["lost"] == "Open the Ai app"
    rig.provider.missing = ""
    rig.provider.change(*rig.provider.rows)
    (message,) = [m for m in rig.step() if m["t"] == "ai"]
    assert "lost" not in message


def test_unusable_rows_are_left_out(rig: Rig) -> None:
    rig.listed(Session("much-too-long", "x", "need"), Session("a", "x", "strange"))
    rig.connect()
    assert rig.board.received("ai") == [{"t": "ai", "n": 0, "s": []}]


def test_alert_once_then_clear(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    rig.provider.change(need(1))
    assert "alert" in kinds(rig.step())
    rig.tell({"t": "ack", "id": "s1"})
    rig.provider.change(need(1), need(2, "work"))
    assert "alert" not in kinds(rig.step())
    rig.provider.change(need(1, "work"))
    assert {"t": "clear", "id": "s1"} in rig.step()


def test_later_stops_the_alert_coming_back_until_it_needs_again(rig: Rig) -> None:
    rig.connect()
    rig.provider.change(need(1))
    rig.app.step()
    rig.tell({"t": "ack", "id": "s1"})
    rig.tell({"t": "later", "id": "s1"})
    rig.board.received()
    rig.tell({"t": "hello", "v": 1})
    assert "alert" not in kinds(rig.board.received())
    rig.provider.change(need(1, "work"))
    rig.step()
    rig.provider.change(replace(need(1), asked=200.0))
    assert "alert" in kinds(rig.step())


def test_nothing_is_resent_for_a_need_that_ended_while_disconnected(rig: Rig) -> None:
    rig.connect()
    rig.provider.change(need(1))
    rig.app.step()
    rig.board.serial.broken = True
    rig.app.step()
    rig.provider.change()
    rig.app.step()
    rig.board.clock.now += 5
    rig.app.step()
    rig.board.received()
    rig.tell({"t": "hello", "v": 1})
    assert kinds(rig.board.received()) == [
        "time",
        "audio",
        "ai",
        "info",
        "game",
        "stats",
    ]


def test_open_calls_the_provider(rig: Rig) -> None:
    rig.connect()
    rig.tell({"t": "open", "id": "s1"})
    rig.tell({"t": "open", "id": 5})
    assert rig.provider.opened == ["s1"]


def test_buttons(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    rig.tell({"t": "btn", "k": "mic"})
    assert rig.mic.muted
    assert rig.board.received("audio") == [{"t": "audio", "mic": True, "all": False, "vol": 50}]
    rig.tell({"t": "btn", "k": "all"})
    assert rig.spk.muted
    assert rig.board.received("audio") == [{"t": "audio", "mic": True, "all": True, "vol": 50}]
    rig.tell({"t": "btn", "k": "lock"})
    rig.tell({"t": "btn", "k": ["x"]})
    assert rig.actions.done == ["lock"]


def test_every_button_is_answered_once(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    for key, works in (("task", True), ("task", False), ("mic", True), ("all", True)):
        rig.actions.works = works
        rig.tell({"t": "btn", "k": key})
        assert rig.board.received("did") == [{"t": "did", "k": key, "ok": works}]


def test_a_button_that_changes_or_breaks_nothing_is_answered_with_no(
    rig: Rig, monkeypatch: pytest.MonkeyPatch
) -> None:
    rig.connect()
    rig.board.received()
    monkeypatch.setattr(rig.app._audio, "toggle_mic", lambda: None)
    rig.tell({"t": "btn", "k": "mic"})
    assert rig.board.received("did") == [{"t": "did", "k": "mic", "ok": False}]

    def broken(key: str) -> bool:
        raise OSError

    monkeypatch.setattr(rig.actions, "perform", broken)
    rig.tell({"t": "btn", "k": "snip"})
    assert rig.board.received("did") == [{"t": "did", "k": "snip", "ok": False}]


def test_outside_audio_changes_are_reported_once(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    rig.spk.muted = rig.mic.muted = True
    rig.events.put("audio")
    rig.events.put("devices")
    assert rig.step() == [{"t": "audio", "mic": True, "all": True, "vol": 50}]
    assert rig.backend.rewatched == 1
    rig.events.put("audio")
    assert rig.step() == []


def test_failures_do_not_stop_the_app_or_log_names(
    rig: Rig, caplog: pytest.LogCaptureFixture
) -> None:
    caplog.set_level(logging.DEBUG)
    rig.listed(need(1), Session("much-too-long", "SECRET-NAME", "need"))
    rig.connect()
    rig.provider.broken = True
    rig.provider.change()
    rig.tell({"t": "open", "id": "s1"})
    rig.board.received()
    rig.board.clock.now += 1
    assert "stats" in kinds(rig.step())
    assert "SECRET-NAME" not in caplog.text and "Name 1" not in caplog.text


def test_only_one_instance() -> None:
    name = f"Local\\DeskDeckTest-{uuid.uuid4()}"
    first = app.acquire_single_instance(name)
    assert first is not None
    assert app.acquire_single_instance(name) is None


def test_log_rotates_under_the_given_folder(tmp_path: Path) -> None:
    handler = app.setup_logging(tmp_path / "logs")
    try:
        assert handler.maxBytes > 0 and handler.backupCount > 0
        logging.getLogger("deskdeck.x").warning("hello")
        assert "hello" in (tmp_path / "logs" / "companion.log").read_text()
    finally:
        logging.getLogger("deskdeck").removeHandler(handler)
        handler.close()


def test_need_raised_before_the_board_connects_is_alerted_after_hello(rig: Rig) -> None:
    rig.provider.change(need(1))
    rig.connect()
    assert kinds(rig.board.received()) == [
        "hi",
        "alert",
        "time",
        "audio",
        "ai",
        "info",
        "game",
        "stats",
    ]


def test_a_new_ask_from_a_dismissed_session_alerts_again(rig: Rig) -> None:
    rig.connect()
    rig.provider.change(need(1))
    rig.app.step()
    rig.tell({"t": "ack", "id": "s1"})
    rig.tell({"t": "later", "id": "s1"})
    rig.board.received()
    assert rig.provider.on_need
    rig.provider.on_need(replace(need(1), asked=200.0))
    assert "alert" in kinds(rig.step())


def test_notes_are_dropped_while_disconnected(rig: Rig) -> None:
    rig.app.step()
    rig.info.note("a", "b")
    rig.app.step()
    rig.connect()
    assert rig.board.received("note") == []


def test_ai_alerts_go_out_before_notes(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    rig.info.note("a", "b")
    rig.provider.change(need(1), need(2))
    sent = [k for k in kinds(rig.step()) if k in ("alert", "note")]
    assert sent == ["alert"]
    rig.tell({"t": "ack", "id": "s1"})
    assert [k for k in kinds(rig.board.received()) if k in ("alert", "note")] == ["alert", "note"]


def test_start_and_stop_reach_both_providers(rig: Rig) -> None:
    rig.app.start()
    assert rig.provider.running and rig.info.running
    rig.app.stop()
    assert not rig.provider.running and not rig.info.running


def test_a_broken_ai_provider_does_not_stop_the_rest(rig: Rig) -> None:
    rig.provider.broken = True
    rig.app.start()
    assert rig.info.running
    rig.connect()
    rig.board.received()
    rig.info.note("a", "b")
    assert kinds(rig.step()) == ["note"]


def test_an_answered_alert_is_not_retried(rig: Rig) -> None:
    rig.connect()
    rig.provider.change(need(1))
    rig.app.step()
    rig.tell({"t": "later", "id": "s1"})
    rig.board.received()
    rig.board.clock.now += 1.1
    assert "alert" not in kinds(rig.step())


def test_ids_outside_the_allowed_text_are_left_out(rig: Rig) -> None:
    rig.listed(Session("a\u00e9", "x", "need"), Session("a\x7f", "x", "work"))
    rig.connect()
    assert rig.board.received("ai") == [{"t": "ai", "n": 0, "s": []}]


def test_start_restores_a_device_left_muted_by_an_earlier_run(rig: Rig, tmp_path: Path) -> None:
    (tmp_path / "a.json").write_text('{"active": false, "prior": {"spk": false}}')
    rig.spk.muted = True
    control = AudioController(rig.backend, tmp_path / "a.json")
    deck = app.App(
        rig.board.link,
        rig.backend,
        control,
        rig.actions,
        Stats_(),
        rig.provider,
        rig.events,
        flags=Flags(tmp_path / "cleared.json"),
    )
    deck.start()
    assert not rig.spk.muted


def test_hello_resends_open_alerts_but_not_those_put_off(rig: Rig) -> None:
    rig.connect()
    rig.provider.change(need(1), need(2))
    rig.app.step()
    rig.tell({"t": "ack", "id": "s1"})
    rig.tell({"t": "ack", "id": "s2"})
    rig.tell({"t": "later", "id": "s1"})
    rig.board.received()
    rig.tell({"t": "hello", "v": 1})
    assert [m["id"] for m in rig.board.received("alert")] == ["s2"]


def alert(n: int, row: str = "r1") -> Session:
    return Session(f"s-{n}", "Deck", "need", row)


def test_each_alert_of_one_ai_is_its_own(rig: Rig) -> None:
    rig.listed(Session("r1", "Deck", "need"))
    rig.connect()
    rig.board.received()
    assert rig.provider.on_need and rig.provider.on_clear
    rig.provider.on_need(alert(1))
    assert [m["id"] for m in rig.step() if m["t"] == "alert"] == ["s-1"]
    rig.tell({"t": "ack", "id": "s-1"})
    rig.provider.on_need(alert(2))
    assert [m["id"] for m in rig.step() if m["t"] == "alert"] == ["s-2"]
    rig.tell({"t": "ack", "id": "s-2"})
    rig.provider.on_clear("s-1")
    assert rig.step() == [{"t": "clear", "id": "s-1"}]
    rig.tell({"t": "hello", "v": 1})
    assert [m["id"] for m in rig.board.received("alert")] == ["s-2"]


def test_open_and_later_by_alert_id(rig: Rig) -> None:
    rig.connect()
    assert rig.provider.on_need
    for n in (1, 2, 3):
        rig.provider.on_need(alert(n))
    rig.app.step()
    rig.tell({"t": "open", "id": "s-1"})
    rig.tell({"t": "later", "id": "s-2"})
    assert rig.provider.opened == ["s-1"]
    rig.board.received()
    rig.tell({"t": "hello", "v": 1})
    assert [m["id"] for m in rig.board.received("alert")] == ["s-3"]


def test_later_by_row_id_puts_off_the_whole_ai(rig: Rig) -> None:
    rig.connect()
    assert rig.provider.on_need
    for n, row in ((1, "r1"), (2, "r1"), (3, "r2")):
        rig.provider.on_need(alert(n, row))
    rig.app.step()
    rig.board.received()
    rig.tell({"t": "later", "id": "r1"})
    assert [m["id"] for m in rig.board.received("clear")] == ["s-1", "s-2"]
    rig.tell({"t": "open", "id": "r1"})
    assert rig.provider.opened == ["r1"]
    rig.tell({"t": "hello", "v": 1})
    assert [m["id"] for m in rig.board.received("alert")] == ["s-3"]


def last(rig: Rig, kind: str) -> Any:
    return rig.board.received(kind)[-1]["s"]


FAILED = ("Backup", "Last one failed", 1, "backup", "monday")


def test_a_cleared_row_stays_clear_until_something_new(rig: Rig, tmp_path: Path) -> None:
    rig.connect()
    rig.info.change(FAILED, ("C: free", "8 GB left", 1, "disk", "low"))
    rig.step()
    rig.tell({"t": "clear", "p": "more", "k": "Backup"})
    assert [row[2] for row in last(rig, "info")] == [0, 1]
    rig.info.change(FAILED)
    rig.step()
    rig.tell({"t": "hello", "v": 1})
    assert last(rig, "info") == [["Backup", "Last one failed", 0, "backup"]]

    again = Rig(tmp_path)  # after a restart
    again.info.items = [FAILED]
    again.app.start()
    again.connect()
    assert last(again, "info")[0][2] == 0
    again.info.change((*FAILED[:4], "tuesday"))
    again.step()
    again.tell({"t": "hello", "v": 1})
    assert last(again, "info")[0][2] == 1


def test_the_same_trouble_after_a_good_spell_is_new(rig: Rig) -> None:
    rig.connect()
    rig.info.change(FAILED)
    rig.step()
    rig.tell({"t": "clear", "p": "more", "k": "Backup"})
    rig.info.change(("Backup", "--", 0, "backup"))  # not read, so nothing is known
    rig.info.change(FAILED)
    rig.step()
    rig.tell({"t": "hello", "v": 1})
    assert last(rig, "info")[0][2] == 0
    rig.info.change(("Backup", "Done", 0, "backup"))
    rig.step()
    rig.info.change(FAILED)
    assert rig.step()[-1]["s"][0][2] == 1


def test_a_clear_is_always_answered_and_never_trusted(rig: Rig) -> None:
    rig.connect()
    rig.info.change(FAILED)
    rig.step()
    for message in (
        {"p": "more", "k": "Nobody"},
        {"p": "more"},
        {"p": 4, "k": "Backup"},
        {"p": "pc", "k": "CPU"},
    ):
        rig.tell({"t": "clear", **message})
    rig.tell({"t": "clear", "p": "more", "k": "Nobody"})
    assert last(rig, "info")[0][2] == 1


def asking(at: float = 100.0) -> Session:
    return Session("r1", "Deck", "need", icon="ai", asked=at)


@pytest.mark.parametrize(
    "how",
    [
        {"t": "clear", "p": "ai", "k": "r1"},
        {"t": "later", "id": "s-1"},
        {"t": "open", "id": "s-1"},
        {"t": "open", "id": "r1"},
    ],
)
def test_a_waiting_ai_is_cleared_but_still_reads_as_waiting(
    rig: Rig, how: dict[str, object]
) -> None:
    rig.connect()
    rig.listed(asking())
    assert rig.provider.on_need
    rig.provider.on_need(replace(alert(1), asked=100.0))
    rig.step()
    rig.tell(how)
    assert last(rig, "ai") == [["r1", "Deck", "need", None, "ai", False, 1]]
    rig.tell({"t": "hello", "v": 1})
    messages = rig.board.received()
    assert "alert" not in kinds(messages)
    rig.provider.on_need(replace(alert(2), asked=200.0))  # needs you once more
    rig.listed(asking(at=200.0))
    rig.step()
    rig.tell({"t": "hello", "v": 1})
    assert last(rig, "ai") == [["r1", "Deck", "need", None, "ai", False]]


def test_an_alert_answered_before_its_row_arrives_clears_the_row(rig: Rig) -> None:
    rig.connect()
    assert rig.provider.on_need
    rig.provider.on_need(replace(alert(1), asked=100.0))
    rig.step()
    rig.tell({"t": "open", "id": "s-1"})
    rig.listed(asking())
    rig.step()
    rig.tell({"t": "hello", "v": 1})
    assert last(rig, "ai") == [["r1", "Deck", "need", None, "ai", False, 1]]


def test_what_was_dealt_with_stays_quiet_after_a_restart(rig: Rig, tmp_path: Path) -> None:
    Flags(tmp_path / "cleared.json").answered("ai:r1", 100.0)
    rig.app._flags = Flags(tmp_path / "cleared.json")
    rig.connect()
    assert rig.provider.on_need
    rig.provider.on_need(replace(alert(1), asked=100.0))
    assert "alert" not in kinds(rig.step())
    rig.provider.on_need(replace(alert(2), asked=110.0))
    assert "alert" in kinds(rig.step())


def test_news_that_comes_in_during_a_step_is_read_in_the_next(
    rig: Rig, monkeypatch: pytest.MonkeyPatch
) -> None:
    rig.connect()
    reads: list[str] = []
    monkeypatch.setattr(rig.app, "_read_sessions", lambda: reads.append("read"))
    apply = rig.app._apply_asks

    def late() -> None:
        monkeypatch.setattr(rig.app, "_apply_asks", apply)
        rig.app._events.put("status")
        apply()

    monkeypatch.setattr(rig.app, "_apply_asks", late)
    rig.app._events.put("status")
    rig.app.step()
    rig.app.step()
    rig.app.step()
    assert reads == ["read", "read"]


class Stuck:
    """A call that does not return until released."""

    def __init__(self) -> None:
        self.entered = threading.Event()
        self.release = threading.Event()
        self.hang = False

    def __call__(self) -> None:
        if self.hang:
            self.entered.set()
            self.release.wait(10)


def step_until(rig: Rig, kind: str) -> list[dict[str, object]]:
    seen: list[dict[str, object]] = []
    deadline = time.monotonic() + 5
    while kind not in kinds(seen) and time.monotonic() < deadline:
        seen += rig.step()
        time.sleep(0.01)
    assert kind in kinds(seen)
    return seen


@pytest.mark.parametrize("call", ["sessions", "open_session", "start", "rows", "state"])
def test_a_hanging_provider_call_stalls_nothing(tmp_path: Path, call: str) -> None:
    rig = Rig(tmp_path, app.Worker)
    stuck = Stuck()
    owners = {"rows": rig.info, "state": rig.game}
    target = owners.get(call, rig.provider)
    real = getattr(target, call)

    def slow(*args: str) -> object:
        stuck()
        return real(*args)

    setattr(target, call, slow)
    rig.app.start()
    rig.connect()
    rig.board.received()
    rig.listed(need(1, "work"))
    step_until(rig, "ai")
    stuck.hang = True
    started = time.monotonic()
    if call == "sessions":
        rig.listed(need(2))
    elif call == "rows":
        rig.info.change(("a", "b", 0))
    elif call == "start":
        rig.app.start()
    elif call == "state":
        rig.game.change("busy")
    else:
        rig.tell({"t": "open", "id": "s1"})
    rig.app.step()
    assert stuck.entered.wait(2)
    rig.board.received()
    rig.tell({"t": "btn", "k": "mic"})
    rig.tell({"t": "btn", "k": "lock"})
    rig.board.clock.now += 1
    sent = kinds(rig.step())
    assert rig.mic.muted and rig.actions.done == ["lock"] and "stats" in sent
    if target is rig.provider:
        rig.info.note("x", "y")
        step_until(rig, "note")
    else:
        rig.listed(need(3, "done"))
        step_until(rig, "ai")
    assert time.monotonic() - started < 5
    # The last known list is still what a reconnecting board gets.
    rig.tell({"t": "hello", "v": 1})
    assert rig.board.received("ai")[0]["n"] == 1
    stuck.release.set()


def test_info_is_sent_on_change_and_cleaned(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    rig.info.change(*(("L\u00e9" + "l" * 30, "v" * 30, n % 2, "disk") for n in range(14)))
    (message,) = rig.step()
    assert len(message["s"]) == 12  # type: ignore[arg-type]
    assert message["s"][1] == ["L?" + "l" * 16, "v" * 20, 1, "disk"]  # type: ignore[index]
    rig.info.on_change()  # type: ignore[misc]
    assert rig.step() == []
    rig.tell({"t": "hello", "v": 1})
    assert rig.board.received("info") == [message]


def test_info_stays_within_one_line(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    rig.info.change(*[('"' * 18, "\u00b0" * 20, 0, "cube")] * 12)
    (message,) = rig.step()
    assert len(encode(message)) <= MAX_LINE and len(message["s"]) == 12  # type: ignore[arg-type]


def test_a_broken_info_provider_keeps_the_last_list(rig: Rig) -> None:
    rig.connect()
    rig.info.change(("a", "1", 0, "globe"))
    rig.app.step()
    rig.info.broken = True
    rig.info.change()
    rig.app.step()
    rig.board.received()
    rig.tell({"t": "hello", "v": 1})
    assert rig.board.received("info") == [{"t": "info", "s": [["a", "1", 0, "globe"]]}]


def test_a_hot_note_from_the_info_feed_is_marked(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    assert rig.info.on_note
    rig.info.on_note("Disk nearly full", "C: has 8 GB left", True)
    (sent,) = rig.step()
    assert sent["hot"] and sent["warn"] and sent["go"] == "more"


def test_waiting_messages_go_alerts_audio_stats_then_notes(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    rig.board.clock.now += 1
    rig.mic.muted = True
    rig.events.put("audio")
    assert rig.info.on_note
    rig.info.on_note("a", "b", False)
    rig.events.put(app.Needed(need(1)))
    assert kinds(rig.step()) == ["alert", "audio", "stats", "note"]


def test_info_is_started_and_stopped(rig: Rig) -> None:
    rig.app.start()
    assert rig.info.running
    rig.app.stop()
    assert not rig.info.running


def test_stop_reaches_every_provider_past_hung_reads_within_one_deadline(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    monkeypatch.setattr(app, "_STOP_WITHIN", 0.5)
    rig = Rig(tmp_path, app.Worker)
    release = threading.Event()

    def hang() -> list[object]:
        release.wait(10)
        return []

    for target, call in ((rig.provider, "sessions"), (rig.info, "rows")):
        setattr(target, call, hang)
    rig.app.start()
    started = time.monotonic()
    rig.app.stop()
    took = time.monotonic() - started
    release.set()
    assert not (rig.provider.running or rig.info.running)
    assert took < 1.0


def test_an_alert_cleared_before_hello_is_handled_does_not_chime(rig: Rig) -> None:
    rig.connect()
    rig.provider.change(need(1))
    rig.app.step()
    rig.tell({"t": "ack", "id": "s1"})
    rig.board.received()
    rig.provider.change()
    rig.tell({"t": "hello", "v": 1})
    assert "alert" not in kinds(rig.board.received())


def acked(rig: Rig) -> list[str]:
    """Answer every alert until the PC has no more to send."""
    ids: list[str] = []
    rig.app.step()
    while batch := rig.board.received("alert"):
        for message in batch:
            ids.append(message["id"])
            rig.tell({"t": "ack", "id": message["id"]})
    return ids


def test_the_board_is_never_given_more_than_eight_open_alerts(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    asks = [need(n) for n in range(11)]
    rig.provider.change(*asks)
    assert acked(rig) == [f"s{n}" for n in range(8)]
    rig.provider.change(*asks[1:])
    sent = rig.step()
    assert [m["t"] for m in sent if m["t"] in ("clear", "alert")] == ["clear", "alert"]
    assert [m["id"] for m in sent if m["t"] == "alert"] == ["s8"]
    rig.tell({"t": "ack", "id": "s8"})
    rig.tell({"t": "later", "id": "s1"})
    assert acked(rig) == ["s9"]
    rig.tell({"t": "hello", "v": 1})
    assert acked(rig) == [f"s{n}" for n in range(2, 10)]


def test_time_follows_the_minute_the_zone_and_the_clock(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    for _ in range(5):
        assert "time" not in kinds(rig.after(11))
    assert [m for m in rig.after(5) if m["t"] == "time"] == [
        {"t": "time", "epoch": 1_798_156_860, "off": -300}
    ]
    rig.off = -240
    assert [m["off"] for m in rig.step() if m["t"] == "time"] == [-240]
    rig.skew = -3600
    assert [m["epoch"] for m in rig.step() if m["t"] == "time"] == [1_798_153_260]
    assert "time" not in kinds(rig.step())


def test_a_drag_applies_only_the_newest_volume_and_always_the_last(rig: Rig) -> None:
    rig.spk.muted = True
    rig.connect()
    rig.board.received()
    rig.board.says(*({"t": "vol", "v": v} for v in (10, 20, 30)))
    assert rig.spk.volume_writes == []
    assert rig.step() == [{"t": "audio", "mic": False, "all": False, "vol": 30}]
    rig.board.says({"t": "vol", "v": 55}, {"t": "vol", "v": 70, "end": True})
    rig.step()
    rig.step()
    assert rig.spk.volume_writes == [0.3, 0.7]
    assert rig.spk.muted
    rig.tell({"t": "vol", "v": "loud"})
    rig.tell({"t": "vol", "v": True})
    rig.tell({"t": "vol"})
    assert rig.spk.volume_writes == [0.3, 0.7]


def test_game_state_is_sent_on_change_and_a_failure_is_unknown(rig: Rig) -> None:
    rig.game.value = "free"
    rig.app.start()
    rig.connect()
    assert rig.board.received("game") == [{"t": "game", "s": "free"}]
    rig.game.change("busy")
    assert rig.step() == [{"t": "game", "s": "busy"}]
    rig.game.change("busy")
    assert rig.step() == []
    rig.game.change("playing")
    assert rig.step() == [{"t": "game", "s": "unknown"}]
    rig.game.change("free")
    rig.step()
    rig.game.broken = True
    rig.game.change("free")
    assert rig.step() == [{"t": "game", "s": "unknown"}]
    rig.app.stop()
    assert not rig.game.running


def notes_after(rig: Rig, seconds: float = 13) -> list[dict[str, object]]:
    sent = rig.step()
    rig.board.clock.now += seconds
    return [m for m in sent + rig.step() if m["t"] == "note"]


def test_a_session_finishing_says_nothing(rig: Rig) -> None:
    rig.listed(need(1, "work"))
    rig.connect()
    rig.board.received()
    rig.listed(need(1, "done"))
    sent = rig.step() + rig.step()
    assert "ai" in kinds(sent) and not {"note", "alert"} & set(kinds(sent))


@pytest.mark.parametrize(
    ("name", "line", "extra"),
    [
        ("Disk nearly full", "C: has 8 GB left", {"icon": "disk", "go": "more", "warn": True}),
        ("Other", "thing", {}),
    ],
)
def test_info_notes_open_their_page(
    rig: Rig, name: str, line: str, extra: dict[str, object]
) -> None:
    rig.connect()
    rig.board.received()
    assert rig.info.on_note
    rig.info.on_note(name, line, False)
    assert notes_after(rig) == [{"t": "note", "name": name, "line": line, **extra}]


def test_a_hot_pc_is_told_once_until_it_has_cooled(rig: Rig) -> None:
    rig.connect()
    rig.board.received()

    def run(temp: int | None, seconds: int) -> list[dict[str, object]]:
        rig.stats.temp = temp
        found: list[dict[str, object]] = []
        for _ in range(seconds):
            found += [m for m in rig.after(1) if m["t"] == "note"]
        return found

    assert run(95, 5) + run(70, 2) + run(95, 5) == []  # short spikes
    assert run(92, 30) == [
        {
            "t": "note",
            "name": "PC running hot",
            "line": "CPU at 92\u00b0C",
            "icon": "temp",
            "go": "pc",
            "warn": True,
        }
    ]
    assert run(85, 5) + run(95, 30) == []  # never cooled
    run(60, 2)
    assert len(run(95, 20)) == 1


def test_the_offset_is_the_one_windows_uses_now() -> None:
    here = datetime.now().astimezone().utcoffset()
    assert here is not None
    assert app.local_offset() == here.total_seconds() // 60


def test_the_volume_is_repeated_once_the_board_listens_again(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    rig.tell({"t": "vol", "v": 70, "end": True})
    assert [m["vol"] for m in rig.board.received("audio")] == [70]
    assert [m["vol"] for m in rig.after(0.7) if m["t"] == "audio"] == [70]
    assert "audio" not in kinds(rig.after(1))


def test_a_change_that_arrives_between_two_drains_is_not_lost(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    drain = rig.app._drain
    late = ["info"]

    def drain_then_change() -> list[app.Event]:
        found = drain()
        if late:
            rig.info.items = [(late.pop(), "b", 0, "", "")]
            rig.events.put("info")
        return found

    rig.app._drain = drain_then_change  # type: ignore[method-assign]
    assert "info" in kinds(rig.step() + rig.step())


def test_a_game_provider_whose_poll_never_returns_is_reported_unknown(tmp_path: Path) -> None:
    clock = Clock()
    release = threading.Event()
    hang = False

    def processes() -> list[Proc]:
        if hang:
            release.wait(10)
        return []

    class Idle:
        def sample(self) -> None:
            pass

        def read(self) -> Card:
            return Card(12.0, {}, {})

    game = GameReady(
        None, (), None, clock, processes, card=Idle(), left=lambda: 20.0, front=lambda: 0
    )
    for _ in range(15):
        clock.now += 5
        game.poll()
    assert game.state() == "free"
    rig = Rig(tmp_path, game=game)
    rig.board.clock.now = clock.now
    game._clock = rig.board.clock
    rig.app._read_game()
    rig.connect()
    assert [m["s"] for m in rig.board.received("game")] == ["free"]
    hang = True
    stuck = threading.Thread(target=game.poll, daemon=True)
    stuck.start()
    sent = [m for _ in range(8) for m in rig.after(5) if m["t"] == "game"]
    release.set()
    stuck.join(5)
    assert [m["s"] for m in sent] == ["unknown"]
    assert sent[0]["use"] == [None] * 4 and "too long" in str(sent[0]["why"])


def test_touches_are_recorded_only_when_tracing(tmp_path: Path) -> None:
    rig = Rig(tmp_path)
    rig.connect()
    assert "trace" not in kinds(rig.board.received())
    touch = {"t": "touch", "x0": 1, "y0": 2, "kind": "tap", "hit": "mic"}
    rig.tell(touch)
    assert not list(tmp_path.glob("*.jsonl"))
    rig.app.trace = tmp_path / "touch.jsonl"
    rig.tell({"t": "hello", "v": 1})
    assert {"t": "trace", "on": True} in rig.board.received()
    rig.tell(touch)
    rig.tell(touch)
    lines = rig.app.trace.read_text().splitlines()
    assert [json.loads(line) for line in lines] == [touch, touch]


def test_rows_and_alerts_say_how_long_and_whether_a_tap_opens_something(rig: Rig) -> None:
    since = int(rig.wall()) - 150
    rig.listed(
        Session("a", "Chat", "need", since=since, icon="model", opens=True),
        Session("b", "Code", "work", since=since),
    )
    rig.connect()
    (message,) = rig.board.received("ai")
    assert message["s"] == [
        ["a", "Chat", "need", 2, "model", True],
        ["b", "Code", "work", 2, "", False],
    ]
    for _ in range(12):
        rig.after(10)
    rig.listed(*rig.provider.rows)
    assert "ai" not in kinds(rig.step())  # the board counts the minutes itself
    assert rig.provider.on_need
    rig.provider.on_need(Session("q1", "Chat", "need", row="a", opens=True))
    assert [m for m in rig.step() if m["t"] == "alert"] == [
        {"t": "alert", "id": "q1", "name": "Chat", "opens": True}
    ]


def test_the_board_is_turned_only_if_the_settings_say_so(rig: Rig) -> None:
    rig.connect()
    assert "flip" not in kinds(rig.board.received())
    rig.app._flip = True
    rig.tell({"t": "hello", "v": 1})
    assert {"t": "flip", "on": True} in rig.board.received()


def test_check_explains_the_settings(tmp_path: Path) -> None:
    path, lines = tmp_path / "config.toml", list[str]()
    assert app.check(path, lines.append) == 0
    assert "no config.toml yet" in lines[0]
    path.write_text('[[ai.source]]\nid = "chat"\nicon = "robot"')
    assert app.check(path, lines.append) == 1
    assert lines[-1].startswith("Problem: the AI 'chat': icon is one of")


# ---- several questions of one AI ----


def ask(alert: str, asked: float) -> Session:
    return Session(alert, "P", "need", row="p", asked=asked)


def project(rig: Rig, state: str = "need", asked: float = 0.0) -> None:
    rig.listed(Session("p", "P", state, asked=asked))


def cleared(messages: list[dict[str, object]]) -> bool:
    (row,) = [m for m in messages if m["t"] == "ai"][-1]["s"]  # type: ignore[index]
    return len(row) > 6 and row[6] == 1


def test_dismissing_the_older_question_last_keeps_the_newer_one_dealt_with(rig: Rig) -> None:
    rig.connect()
    now = rig.wall()
    rig.events.put(app.Needed(ask("a1", now)))
    rig.events.put(app.Needed(ask("a2", now + 100)))
    project(rig, asked=now + 100)
    rig.step()
    rig.tell({"t": "later", "id": "a2"})
    assert not cleared(rig.board.received())  # the other session still asks
    rig.tell({"t": "later", "id": "a1"})
    assert cleared(rig.board.received())


def test_a_row_tapped_before_its_list_caught_up_stays_dealt_with(rig: Rig) -> None:
    rig.connect()
    project(rig, "work")
    rig.step()
    now = rig.wall()
    rig.events.put(app.Needed(ask("a1", now)))
    rig.step()
    rig.tell({"t": "later", "id": "p"})
    project(rig, asked=now)
    assert cleared(rig.step())


def test_a_new_question_right_after_an_answered_one_still_alerts(rig: Rig) -> None:
    rig.connect()
    now = rig.wall()
    rig.events.put(app.Needed(ask("a1", now)))
    rig.step()
    rig.tell({"t": "open", "id": "a1"})
    rig.events.put(app.Cleared("a1"))
    rig.events.put(app.Needed(ask("a2", now + 2.5)))
    assert "alert" in kinds(rig.step())


def test_a_change_during_the_step_that_reads_the_last_one_is_read_too(tmp_path: Path) -> None:
    rig = Rig(tmp_path)
    rig.connect()
    rig.step()
    fill, late = rig.app._apply_asks, [need(1, "work")]

    def again() -> None:
        if late:  # the first read is done, and the provider has more
            rig.listed(late.pop())
        fill()

    rig.app._apply_asks = again  # type: ignore[method-assign]
    rig.listed(need(1, "idle"))
    rig.step()
    rig.step()
    sent = rig.step()
    rows = [s.state for s in rig.app._rows.values()]
    assert rows == ["work"], sent


# ---- the gaming panel ----


def test_the_gaming_bar_says_why_and_only_when_it_changes(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    report = GameReport("Shops is using 60%.", (300, None, 5, 0), "Deadlock", True)
    rig.game.report = lambda: report  # type: ignore[method-assign]
    rig.game.change("busy")
    assert rig.step() == [
        {
            "t": "game",
            "s": "busy",
            "why": "Shops is using 60%.",
            "use": [300, None, 5, 0],
            "last": "Deadlock",
            "tuned": True,
        }
    ]
    rig.game.change("busy")
    assert rig.step() == []


def test_a_verdict_goes_to_the_rule_and_its_answer_back(rig: Rig) -> None:
    rig.connect()
    rig.board.received()
    asked: list[str] = []
    rig.game.judge = lambda v: (asked.append(v) or "Stricter now.", True)  # type: ignore
    rig.tell({"t": "fit", "v": "lag"})
    rig.tell({"t": "fit", "v": "rm -rf"})
    rig.tell({"t": "fit", "v": ["lag"]})
    rig.app.step()
    assert asked == ["lag"]
    assert rig.board.received("fit") == [{"t": "fit", "line": "Stricter now.", "undo": True}]


def test_the_board_knows_whether_something_plays(rig: Rig) -> None:
    rig.connect()
    assert rig.board.received("media") == []
    rig.events.put(app.Playing(True))
    assert rig.step() == [{"t": "media", "on": True}]
    rig.tell({"t": "hello", "v": 1})
    assert rig.board.received("media") == [{"t": "media", "on": True}]
    rig.events.put(app.Playing(False, "Song \N{SNOWMAN}", "Someone"))
    paused = {"t": "media", "on": False, "title": "Song ?", "artist": "Someone"}
    assert rig.step() == [paused]
    rig.tell({"t": "hello", "v": 1})
    assert rig.board.received("media") == [paused]
    rig.events.put(app.Playing())
    assert rig.step() == [{"t": "media", "on": False}]


def test_a_tap_opens_only_a_row_that_the_pc_offered(rig: Rig) -> None:
    rig.connect()
    rig.info.openable = {"C: free"}
    rig.info.change(("C: free", "9 GB", 1, "disk"), ("PC on for", "2 h", 0, "clock"))
    rows = [["C: free", "9 GB", 1, "disk", True], ["PC on for", "2 h", 0, "clock"]]
    assert {"t": "info", "s": rows} in rig.step()
    for key in ("C: free", "PC on for", "calc.exe", ["C: free"], None):
        rig.tell({"t": "page", "k": key})
    assert rig.info.opened == ["C: free"]


def test_the_app_ends_with_the_program_that_keeps_it() -> None:
    keeper = subprocess.Popen(
        [sys.executable, "-c", "input()"],
        stdin=subprocess.PIPE,
        creationflags=subprocess.CREATE_NO_WINDOW,
    )
    stop = threading.Event()
    threading.Thread(target=app.leave_with, args=(keeper.pid, stop, 600), daemon=True).start()
    assert not stop.wait(0.2)
    keeper.communicate(b"\n")
    assert stop.wait(5)
