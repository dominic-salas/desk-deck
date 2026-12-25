"""Wires the board to this PC. Run with pythonw for no window."""

import contextlib
import ctypes
import faulthandler
import json
import logging
import os
import queue
import sys
import threading
import time
import traceback
from collections.abc import Callable
from ctypes import wintypes
from dataclasses import asdict, dataclass, field
from logging.handlers import RotatingFileHandler
from pathlib import Path
from types import TracebackType
from typing import Any, Protocol

import psutil

from actions import Actions
from ai_proxy import Proxies
from ai_status import AiStatus
from audio import AudioController, AudioState, Backend, CoreAudio
from config import Config, ConfigError, load
from flags import Flags
from game_ready import GameReady
from link import Link, Message, encode, text
from media import PlayingWatch, Song
from paths import CONFIG, DATA
from pc_info import PcInfo
from provider import (
    GameProvider,
    GameReport,
    InfoProvider,
    Session,
    StatusProvider,
    StubGame,
    StubInfo,
)
from stats import Stats, StatsReader

log = logging.getLogger("deskdeck.app")

_ORDER = {
    state: place
    for place, state in enumerate(("need", "wait", "fail", "maybe", "work", "done", "odd", "idle"))
}
_ROWS = 16
_INFO_ROWS = 12
_BOARD_ALERTS = 8  # it acknowledges a ninth but drops it
_STATS_EVERY = 1.0
_STOP_WITHIN = 6.0
_MINUTE = 60.0  # the time is repeated this often
_CLOCK_MOVED = 2.0
_GAME_EVERY = 1.0  # a provider that has stalled calls nothing back
_BOARD_DEAF = 0.6  # after a drag the board ignores the volume it is told for 0.5 s
_GAME_STATES = ("free", "busy", "unknown")
_VERDICTS = ("fine", "lag", "undo", "reset")
_HOT, _COOL, _HOT_FOR = 90, 80, 10.0  # CPU degrees C and seconds
# Information notes by name: icon and the page a tap opens.
_INFO_NOTES = {
    "Disk nearly full": ("disk", "more"),
}


@dataclass(frozen=True)
class Needed:
    alert: Session


@dataclass(frozen=True)
class Cleared:
    alert_id: str


@dataclass(frozen=True)
class Listed:
    sessions: tuple[Session, ...]
    lost: str = ""


@dataclass(frozen=True)
class InfoList:
    rows: tuple[tuple[str, str, int, str], ...]
    opens: frozenset[str] = frozenset()  # labels of the rows that show something on the PC
    events: dict[str, str] = field(default_factory=dict)  # why a row is at level 1, by label


@dataclass(frozen=True)
class Game:
    state: str
    report: GameReport = GameReport()


@dataclass(frozen=True)
class Judged:
    line: str
    undo: bool


@dataclass(frozen=True)
class Note:
    name: str
    line: str
    hot: bool
    icon: str = ""
    go: str = ""
    warn: bool = False


@dataclass(frozen=True)
class Playing:
    """Whether Play would now pause something, and what is on."""

    on: bool = False
    title: str = ""
    artist: str = ""


# A name for something that changed, a provider's news, or what it gave when read.
Event = str | Needed | Cleared | Listed | InfoList | Game | Judged | Playing | Note


class Runner(Protocol):
    def submit(self, job: Callable[[], None]) -> None: ...

    def signal(self) -> None:
        """Take no more jobs after those already waiting."""
        ...

    def close(self, timeout: float) -> None: ...


class Worker:
    """A thread for one provider, so that a call that hangs holds up only that provider."""

    def __init__(self, name: str) -> None:
        self._jobs: queue.SimpleQueue[Callable[[], None] | None] = queue.SimpleQueue()
        self._thread = threading.Thread(target=self._run, name=name, daemon=True)
        self._thread.start()

    def submit(self, job: Callable[[], None]) -> None:
        self._jobs.put(job)

    def signal(self) -> None:
        self._jobs.put(None)

    def close(self, timeout: float) -> None:
        self._thread.join(timeout)

    def _run(self) -> None:
        while (job := self._jobs.get()) is not None:
            job()


class WatchedBackend(Backend, Protocol):
    def rewatch(self) -> None: ...


class Performer(Protocol):
    def perform(self, key: str) -> bool: ...


class Reader(Protocol):
    def read(self) -> Stats: ...


class App:
    """One thread runs step(). Other threads only put events on the queue.

    Providers are called on their own workers; step() uses what they last gave.
    """

    def __init__(
        self,
        link: Link,
        backend: WatchedBackend,
        audio: AudioController,
        actions: Performer,
        stats: Reader,
        provider: StatusProvider,
        events: "queue.SimpleQueue[Event]",
        clock: Callable[[], float] = time.monotonic,
        make_worker: Callable[[str], Runner] = Worker,
        info: InfoProvider | None = None,
        game: GameProvider | None = None,
        wall: Callable[[], float] = time.time,
        offset: "Callable[[], int] | None" = None,
        trace: Path | None = None,
        flip: bool | None = None,
        flags: Flags | None = None,
    ) -> None:
        self._link = link
        self._backend = backend
        self._audio = audio
        self._actions = actions
        self._stats = stats
        self._provider = provider
        self._info = info or StubInfo()
        self._game = game or StubGame()
        self._playing = Playing()
        self._wall = wall
        self._offset = offset or local_offset
        self._flags = flags or Flags(data_folder() / "cleared.json")
        self.trace = trace  # where the board's touch lines go, if asked for
        self._flip = flip
        self._events = events
        self._clock = clock
        self._began = wall()
        self._stats_at = 0.0
        self._audio_sent: AudioState | None = None
        # What the last lists said, without the ages that the board counts itself.
        self._ai_sent: object = None
        self._lost = ""  # why no AI can report
        self._game_sent: Game | None = None
        self._game_now = Game("unknown")
        self._volume: int | None = None  # the newest one asked for, not yet applied
        self._confirm_at: float | None = None  # when to say the volume again
        self._time_at = 0.0
        self._time_sent = (0, 0.0)  # offset, and how far the clock ran ahead of the steady one
        self._game_at = clock() + _GAME_EVERY
        self._hot_since: float | None = None
        self._hot_told = False
        self._rows: dict[str, Session] = {}
        self._info_sent: Message | None = None
        self._info_list = InfoList(())
        self._queued: set[str] = set()
        self._ai = make_worker("ai-calls")
        self._feed = make_worker("info-calls")
        self._heavy = make_worker("game-calls")
        self._alerts: dict[str, Session] = {}  # open alerts by their own id
        self._dismissed: set[str] = set()
        self._on_board: set[str] = set()
        self._held: list[Event] = []  # taken from the queue, not yet handled
        link.on_message = self._receive
        link.on_hello = self._resend
        provider.on_change = lambda: events.put("status")
        provider.on_need = lambda alert: events.put(Needed(alert))
        provider.on_clear = lambda alert_id: events.put(Cleared(alert_id))
        self._info.on_change = lambda: events.put("info")
        self._info.on_note = lambda name, line, hot: events.put(_info_note(name, line, hot))
        self._game.on_change = lambda: events.put("game")

    def start(self) -> None:
        self._guard(self._update_audio)  # finish a restore left from an earlier run
        self._call(self._ai, self._provider.start)
        self._call(self._feed, self._info.start)
        self._call(self._heavy, self._game.start)
        self._read_sessions()
        self._read_info()
        self._read_game()

    def stop(self) -> None:
        # Not on the workers, where a hung read would be in the way.
        stops = [
            threading.Thread(target=self._guard, args=(provider.stop,), daemon=True)
            for provider in (self._provider, self._info, self._game)
        ]
        workers = (self._ai, self._feed, self._heavy)
        for thread in stops:
            thread.start()
        for worker in workers:
            worker.signal()
        deadline = time.monotonic() + _STOP_WITHIN
        for thread in stops:
            thread.join(max(0.0, deadline - time.monotonic()))
        for worker in workers:
            worker.close(max(0.0, deadline - time.monotonic()))

    def step(self) -> None:
        self._guard(self._link.poll)
        self._held += self._drain()
        if "status" in self._held:
            self._read_sessions()
        if "info" in self._held:
            self._read_info()
        if "game" in self._held:
            self._read_game()
        if self._clock() >= self._game_at:
            self._game_at = self._clock() + _GAME_EVERY
            self._read_game()
        asked = sum(isinstance(event, str) for event in self._held)
        # Order on the wire: alerts, time, audio, stats and lists, then notes.
        self._apply_asks()
        if self._link.ready:
            self._guard(self._keep_time)
        events, self._held = self._held, []
        if "devices" in events:
            self._guard(self._backend.rewatch)
        volume, self._volume = self._volume, None
        if volume is not None:
            self._guard(self._audio.set_volume, volume)
        confirm = self._confirm_at is not None and self._clock() >= self._confirm_at
        if confirm:
            self._confirm_at = self._audio_sent = None
        if confirm or volume is not None or "devices" in events or "audio" in events:
            self._guard(self._update_audio)
        for event in events:
            if isinstance(event, Listed):
                self._guard(self._take_sessions, event)
            elif isinstance(event, InfoList):
                self._info_list = event
                for label, value, level, _ in event.rows:
                    if level == 0 and value != "--":
                        self._flags.over(f"info:{label}")
                self._guard(self._send_info)
            elif isinstance(event, Game):
                self._game_now = event
                self._guard(self._send_game)
            elif isinstance(event, Judged):
                self._link.send({"t": "fit", "line": text(event.line, 80), "undo": event.undo})
            elif isinstance(event, Playing):
                self._playing = event
                self._guard(self._send_playing)
            elif isinstance(event, Note):
                self._guard(self._note, event)
        if self._link.ready and self._clock() >= self._stats_at:
            self._stats_at = self._clock() + _STATS_EVERY
            self._guard(self._send_stats)
        self._guard(self._link.send_notes)
        # News that came in after its read was asked for waits for the next step.
        self._held += [e for e in events if isinstance(e, str)][asked:]

    def _drain(self) -> list[Event]:
        return [self._events.get() for _ in range(self._events.qsize())]

    def _apply_asks(self) -> None:
        """Bring the open alerts up to date, then give the board what it lacks."""
        self._held += self._drain()
        rest: list[Event] = []
        for event in self._held:
            if isinstance(event, Needed):
                self._guard(self._need, event.alert)
            elif isinstance(event, Cleared):
                self._guard(self._clear, event.alert_id)
            else:
                rest.append(event)
        self._held = rest
        self._guard(self._fill_board)

    def _fill_board(self) -> None:
        if not self._link.ready:
            return
        for alert_id, alert in self._alerts.items():
            if len(self._on_board) >= _BOARD_ALERTS:
                return
            if alert_id not in self._on_board and alert_id not in self._dismissed:
                self._on_board.add(alert_id)
                self._link.alert(alert_id, alert.name, alert.opens)
                log.info("alert %s sent", alert_id)

    def _call(self, worker: Runner, work: Callable[..., object], *args: object) -> None:
        worker.submit(lambda: self._guard(work, *args))

    def _read(self, worker: Runner, kind: str, read: Callable[[], None]) -> None:
        # One waiting read is enough, however often a stuck provider says "changed".
        if kind in self._queued:
            return
        self._queued.add(kind)

        def job() -> None:
            self._queued.discard(kind)
            self._guard(read)

        worker.submit(job)

    def _read_sessions(self) -> None:
        self._read(self._ai, "sessions", self._fetch_sessions)

    def _read_info(self) -> None:
        self._read(self._feed, "info", self._fetch_info)

    def _read_game(self) -> None:
        self._read(self._heavy, "game", self._fetch_game)

    def _fetch_sessions(self) -> None:
        """Runs on the AI worker."""
        usable = tuple(s for s in self._provider.sessions() if _usable(s))
        self._events.put(Listed(usable, text(self._provider.lost(), 60)))

    def _fetch_info(self) -> None:
        """Runs on the info worker."""
        listed = list(self._info.rows())[:_INFO_ROWS]
        rows = tuple(
            (text(label, 18), text(value, 20), 1 if level == 1 else 0, icon)
            for label, value, level, icon, _ in listed
        )
        opens = frozenset(text(row[0], 18) for row in listed if self._info.opens(row[0]))
        self._events.put(InfoList(rows, opens, {text(row[0], 18): row[4] for row in listed}))

    def _fetch_game(self) -> None:
        """Runs on the game worker. A failure must never read as free."""
        game = Game("unknown")
        try:
            state, report = self._game.state(), self._game.report()
            if state in _GAME_STATES:
                game = Game(state, report)
        finally:
            self._events.put(game)

    def _judge(self, verdict: str) -> None:
        """Runs on the game worker."""
        self._events.put(Judged(*self._game.judge(verdict)))
        self._fetch_game()

    def run(self, stop: threading.Event) -> None:
        self.start()
        try:
            while not stop.is_set():
                self.step()
                # An open port paces the loop through its read timeout.
                if not self._link.connected:
                    stop.wait(0.05)
        finally:
            self.stop()

    def _guard(self, work: Callable[..., object], *args: object) -> None:
        # Only the type is logged: a message could carry a session name.
        try:
            work(*args)
        except Exception as error:
            log.error("%s failed: %s", getattr(work, "__name__", "step"), type(error).__name__)

    def _resend(self) -> None:
        # The board dropped its alerts on "hi", so only the open ones are sent.
        self._audio_sent = None
        self._ai_sent = None
        self._info_sent = None
        self._game_sent = None
        self._stats_at = 0.0  # stats follow in this same step
        self._on_board.clear()
        self._apply_asks()  # anything already over must not chime
        self._guard(self._send_time)
        self._guard(self._update_audio)
        self._guard(self._send_sessions)
        self._guard(self._send_info)
        self._guard(self._send_game)
        if self._playing != Playing():  # the board starts from nothing
            self._guard(self._send_playing)
        if self._flip is not None:
            self._link.send({"t": "flip", "on": self._flip})
        if self.trace:
            self._link.send({"t": "trace", "on": True})

    def _keep_time(self) -> None:
        """Repeat the time each minute, and at once if the zone or the clock jumps."""
        offset, ahead = self._time_sent
        if (
            self._clock() >= self._time_at
            or self._offset() != offset
            or abs(self._wall() - self._clock() - ahead) > _CLOCK_MOVED
        ):
            self._send_time()

    def _send_time(self) -> None:
        offset, epoch = self._offset(), self._wall()
        if self._link.send({"t": "time", "epoch": int(epoch), "off": offset}):
            self._time_at = self._clock() + _MINUTE
            self._time_sent = (offset, epoch - self._clock())

    def _send_stats(self) -> None:
        stats = self._stats.read()
        self._link.send({"t": "stats", **asdict(stats)})
        self._watch_heat(stats.temp)

    def _watch_heat(self, temp: int | None) -> None:
        """Say once that the CPU stays hot, and again only after it has cooled."""
        if temp is not None and temp <= _COOL:
            self._hot_told = False
        if temp is None or temp < _HOT:
            self._hot_since = None
            return
        if self._hot_since is None:
            self._hot_since = self._clock()
        if not self._hot_told and self._clock() - self._hot_since >= _HOT_FOR:
            self._hot_told = True
            line = f"CPU at {temp}\N{DEGREE SIGN}C"
            self._link.note("PC running hot", line, icon="temp", go="pc", warn=True)

    def _note(self, note: Note) -> None:
        self._link.note(note.name, note.line, note.hot, note.icon, note.go, note.warn)

    def _send_game(self) -> None:
        game = self._game_now
        if game == self._game_sent:
            return
        message: Message = {"t": "game", "s": game.state}
        if game.report != GameReport():
            message["why"] = text(game.report.why, 80)
            message["use"] = list(game.report.use)
            message["last"] = text(game.report.last, 28)
            message["tuned"] = game.report.tuned
        if self._link.send(message):
            self._game_sent = game

    def _send_playing(self) -> None:
        message: Message = {"t": "media", "on": self._playing.on}
        if self._playing.title:
            message["title"] = text(self._playing.title, 60)
            message["artist"] = text(self._playing.artist, 60)
        self._link.send(message)

    def _update_audio(self) -> None:
        self._audio.sync()
        state = self._audio.state()
        if state != self._audio_sent:
            if self._link.send({"t": "audio", **asdict(state)}):
                self._audio_sent = state

    def _take_sessions(self, listed: Listed) -> None:
        self._rows = {s.id: s for s in listed.sessions}
        self._lost = listed.lost
        self._send_sessions()

    def _need(self, alert: Session) -> None:
        if not _usable(alert):
            return
        before = alert.asked < self._began
        if before and self._flags.is_answered(f"ai:{alert.row or alert.id}", alert.asked):
            return  # dealt with on the board before a restart
        self._alerts[alert.id] = alert
        self._dismissed.discard(alert.id)

    def _clear(self, alert_id: str) -> None:
        if self._alerts.pop(alert_id, None) is not None:
            self._dismissed.discard(alert_id)
            self._take_off(alert_id)

    def _take_off(self, alert_id: str) -> None:
        if alert_id in self._on_board:
            self._on_board.discard(alert_id)
            self._link.clear(alert_id)
            log.info("alert %s taken off", alert_id)

    def _send_sessions(self) -> None:
        sessions = sorted(self._rows.values(), key=lambda s: _ORDER[s.state])
        open_rows = {a.row for a in self._alerts.values() if a.id not in self._dismissed}
        shown = [
            (
                s.id,
                text(s.name, 24),
                s.state,
                s.since,
                text(s.icon, 8),
                s.opens,
                s.state == "need"
                and s.id not in open_rows  # its alert is still open
                and self._flags.is_answered(f"ai:{s.id}", s.asked),
            )
            for s in sessions[:_ROWS]
        ]
        said = (len(sessions), shown, self._lost)
        if said == self._ai_sent:
            return
        rows: list[list[Any]] = []
        for session_id, name, state, since, icon, opens, cleared in shown:
            row = [session_id, name, state, self._minutes(since), icon, opens]
            rows.append([*row, 1] if cleared else row)
        message: Message = {"t": "ai", "n": len(sessions), "s": rows}
        if self._lost:
            message["lost"] = self._lost
        while rows and not _fits(message):
            rows.pop()
        if self._link.send(message):
            self._ai_sent = said

    def _minutes(self, since: float) -> int | None:
        """Whole minutes since an epoch time; None for 0, which is unknown."""
        return max(0, int((self._wall() - since) // 60)) if since else None

    def _send_info(self) -> None:
        rows: list[list[Any]] = [list(row) for row in self._info_list.rows]
        for row in rows:
            if row[2] and self._flags.cleared(f"info:{row[0]}", self._info_mark(row[0])):
                row[2] = 0
            if row[0] in self._info_list.opens:
                row.append(True)
        message: Message = {"t": "info", "s": rows}
        while rows and not _fits(message):
            rows.pop()  # quotes and degree signs can push a full list over one line
        if message != self._info_sent and self._link.send(message):
            self._info_sent = message

    def _info_mark(self, label: str) -> str:
        return self._info_list.events.get(label, "")

    def _clear_flag(self, page: str, key: str) -> None:
        """A flagged thing was tapped on the board, which already shows it cleared."""
        if page == "more":
            if any(row[0] == key and row[2] for row in self._info_list.rows):
                self._flags.clear(f"info:{key}", self._info_mark(key))
            self._info_sent = None  # said again even if nothing changed: the board waits for it
            self._send_info()
        elif page == "ai":
            self._answer("later", key)

    def _receive(self, message: Message) -> None:
        kind, key, session_id = message.get("t"), message.get("k"), message.get("id")
        if kind == "btn" and isinstance(key, str):
            self._guard(self._press, key)
        elif kind == "touch":
            if self.trace:
                self._guard(self._record, self.trace, message)
        elif kind == "clear" and isinstance(key, str) and isinstance(page := message.get("p"), str):
            self._guard(self._clear_flag, page, key)
        elif kind == "page" and isinstance(key, str) and key in self._info_list.opens:
            self._call(self._feed, self._info.open_row, key)
        elif kind == "vol" and type(level := message.get("v")) is int:
            self._volume = level  # a drag sends many; the next step applies the newest
            if message.get("end") is True:
                self._confirm_at = self._clock() + _BOARD_DEAF
        elif kind == "fit" and (verdict := message.get("v")) in _VERDICTS:
            self._call(self._heavy, self._judge, verdict)
        elif kind in ("open", "later") and isinstance(session_id, str):
            self._answer(kind, session_id)

    def _record(self, path: Path, message: Message) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("a", encoding="utf-8") as file:
            file.write(json.dumps(message) + "\n")

    def _answer(self, kind: str, session_id: str) -> None:
        """The id is an alert's, or an AI row's."""
        dealt = [self._rows.get(session_id)]
        if session_id in self._alerts:
            dealt = [self._alerts[session_id]]
            self._dismissed.add(session_id)
            self._on_board.discard(session_id)  # the board closed it itself
            self._link.dismiss(session_id)
        else:
            for alert_id, alert in self._alerts.items():
                if alert.row == session_id:
                    dealt.append(alert)  # it can be ahead of its AI's row
                    self._dismissed.add(alert_id)
                    self._take_off(alert_id)  # the board still holds this one
        for asked in dealt:
            if asked and asked.state == "need":
                self._flags.answered(f"ai:{asked.row or asked.id}", asked.asked)
        self._ai_sent = None  # said again even if nothing changed: the board waits for it
        self._guard(self._send_sessions)
        self._guard(self._fill_board)
        if kind == "open":
            self._call(self._ai, self._provider.open_session, session_id)

    def _press(self, key: str) -> None:
        """Always answers: the board shows whether the button really worked."""
        worked = False
        try:
            worked = self._act(key)
        finally:
            self._link.send({"t": "did", "k": text(key, 8), "ok": worked})
        if not worked:
            log.warning("button had no effect")

    def _act(self, key: str) -> bool:
        if key not in ("mic", "all"):
            return self._actions.perform(key)
        before = self._audio.state()
        if key == "mic":
            self._audio.toggle_mic()
        else:
            self._audio.toggle_all()
        self._update_audio()
        after = self._audio.state()
        return (before.mic, before.all) != (after.mic, after.all)


def _usable(session: Session) -> bool:
    return text(session.id, 8) == session.id and session.state in _ORDER


def _fits(message: Message) -> bool:
    try:
        encode(message)
    except ValueError:
        return False
    return True


def _info_note(name: str, line: str, hot: bool) -> Note:
    icon, page = _INFO_NOTES.get(name, ("", ""))
    return Note(name, line, hot, icon, page, warn=name == "Disk nearly full")


class _SystemTime(ctypes.Structure):
    _fields_ = [("parts", wintypes.WORD * 8)]


class _Zone(ctypes.Structure):
    _fields_ = [
        ("bias", wintypes.LONG),
        ("standard_name", wintypes.WCHAR * 32),
        ("standard_date", _SystemTime),
        ("standard_bias", wintypes.LONG),
        ("daylight_name", wintypes.WCHAR * 32),
        ("daylight_date", _SystemTime),
        ("daylight_bias", wintypes.LONG),
    ]


def local_offset() -> int:
    """Minutes local time is ahead of UTC now. Asks Windows, so a new zone shows at once."""
    zone = _Zone()
    kind = ctypes.windll.kernel32.GetTimeZoneInformation(ctypes.byref(zone))
    extra = {1: zone.standard_bias, 2: zone.daylight_bias}.get(kind, 0)
    return -int(zone.bias + extra)


def data_folder() -> Path:
    return DATA


def setup_logging(folder: Path) -> RotatingFileHandler:
    folder.mkdir(parents=True, exist_ok=True)
    handler = RotatingFileHandler(
        folder / "companion.log", maxBytes=500_000, backupCount=2, encoding="utf-8"
    )
    handler.setFormatter(logging.Formatter("%(asctime)s %(levelname)s %(name)s: %(message)s"))
    root = logging.getLogger("deskdeck")
    root.setLevel(logging.INFO)
    root.addHandler(handler)
    logging.getLogger("game_ready").addHandler(handler)
    return handler


def acquire_single_instance(name: str = "Local\\DeskDeckCompanion") -> int | None:
    """Return a mutex handle to keep for the life of the process, or None."""
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateMutexW.restype = wintypes.HANDLE
    kernel32.CreateMutexW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.LPCWSTR]
    handle = kernel32.CreateMutexW(None, False, name)
    already_exists = 183
    if not handle or ctypes.get_last_error() == already_exists:
        if handle:
            kernel32.CloseHandle(wintypes.HANDLE(handle))
        return None
    return int(handle)


def _log_death(what: str, kind: type[BaseException], where: TracebackType | None) -> None:
    """The place and the type only: a message could carry names."""
    last = traceback.extract_tb(where)[-1:]
    log.error("%s died: %s %s", what, kind.__name__, [(f.filename, f.lineno) for f in last])


def leave_with(keeper: int, stop: threading.Event, patience: float = 8.0) -> None:
    """End when keep.py is stopped, or nothing would be left that can stop this program."""
    with contextlib.suppress(psutil.NoSuchProcess):
        psutil.Process(keeper).wait()
    stop.set()
    time.sleep(patience)
    os._exit(0)  # something hangs


def main(arguments: list[str]) -> None:
    if "--check" in arguments:
        sys.exit(check())
    mutex = acquire_single_instance()
    if mutex is None:
        return
    setup_logging(data_folder())
    # Without a window nothing else would say why a thread or the program died.
    threading.excepthook = lambda died: _log_death("a thread", died.exc_type, died.exc_traceback)
    sys.excepthook = lambda kind, _, where: _log_death("the app", kind, where)
    crash = (data_folder() / "crash.log").open("a", encoding="utf-8")  # open until the end
    faulthandler.enable(crash)
    log.info("started")
    try:
        config = load(CONFIG)
    except ConfigError as error:
        log.error("%s. Running without it", error)
        config = Config()
    events: queue.SimpleQueue[Event] = queue.SimpleQueue()
    backend = CoreAudio()
    backend.watch(events.put)
    audio = AudioController(backend, data_folder() / "audio.json")
    link = Link()
    status = AiStatus(config.sources, config.port, unsure_after=config.unsure_after * 60)
    proxies = Proxies(config.sources, status, config.settle)
    game = GameReady(data_folder(), config.heavy, config.limits)
    app = App(
        link,
        backend,
        audio,
        Actions(config.hotkey, gaming=game.game_in_front),
        StatsReader(),
        status,
        events,
        info=PcInfo(config.disks),
        game=game,
        trace=data_folder() / "touch.jsonl" if "--trace" in arguments else None,
        flip=config.flip,
    )

    def tell(song: Song) -> None:
        shown = (song.title, song.artist) if config.song else ("", "")
        events.put(Playing(song.playing, *shown))

    playing = PlayingWatch(tell)
    playing.start()
    proxies.start()
    stop = threading.Event()
    if "--keeper" in arguments:
        keeper = int(arguments[arguments.index("--keeper") + 1])
        threading.Thread(target=leave_with, args=(keeper, stop), daemon=True).start()
    try:
        app.run(stop)
    except KeyboardInterrupt:
        pass
    finally:
        playing.stop()
        proxies.stop()
        link.close()
        backend.close()
        log.info("stopped")


def check(path: Path = CONFIG, out: Callable[[str], None] = print) -> int:
    """--check: say what the settings mean, without a board, sound or a port."""
    try:
        config = load(path)
    except ConfigError as error:
        out(f"Problem: {error}")
        return 1
    if not path.exists():
        out("There is no config.toml yet, so the AI page stays empty.")
    for source in config.sources:
        watched = f", watching {source.server} on port {source.listen}" if source.server else ""
        out(f"AI {source.id}: shown as {source.name!r}{watched}")
    out(f"AIs report to http://127.0.0.1:{config.port}/ai")
    out("Heavy programs: " + (", ".join(config.heavy) or "none named"))
    return 0


if __name__ == "__main__":
    main(sys.argv[1:])
