"""What the app needs from its sources: AI flags, information rows and whether it is busy."""

from collections.abc import Callable, Sequence
from dataclasses import dataclass
from typing import Protocol


@dataclass(frozen=True)
class Session:
    id: str  # at most 8 characters
    name: str
    state: str  # "need", "wait", "fail", "maybe", "work", "done", "odd" or "idle"
    row: str = ""  # on an alert, the id of its AI's row; id is then the alert's own
    since: float = 0.0  # epoch seconds when the current state began, 0 if unknown
    icon: str = ""  # an icon key of the board
    opens: bool = False  # whether open_session() shows something on the PC
    asked: float = 0.0  # on "need" only: epoch seconds when that came up


class StatusProvider(Protocol):
    on_change: Callable[[], None] | None
    """Set by the app. Call it, from any thread, when sessions() would differ."""
    on_need: Callable[[Session], None] | None
    """Set by the app. Call it once each time a session starts needing the user."""
    on_clear: Callable[[str], None] | None
    """Set by the app. Call it with an alert's id once that session stops needing the user."""

    def start(self) -> None: ...

    def stop(self) -> None: ...

    def sessions(self) -> Sequence[Session]: ...

    def lost(self) -> str:
        """Why sessions() is not complete, at most 60 characters, or nothing."""
        ...

    def open_session(self, session_id: str) -> None: ...


class StubProvider:
    def __init__(self) -> None:
        self.on_change: Callable[[], None] | None = None
        self.on_need: Callable[[Session], None] | None = None
        self.on_clear: Callable[[str], None] | None = None

    def start(self) -> None:
        return None

    def stop(self) -> None:
        return None

    def sessions(self) -> Sequence[Session]:
        return []

    def lost(self) -> str:
        return ""

    def open_session(self, session_id: str) -> None:
        return None


class InfoProvider(Protocol):
    on_change: Callable[[], None] | None
    """Set by the app. Call it, from any thread, when rows() would differ."""
    on_note: Callable[[str, str, bool], None] | None
    """Set by the app. Call it with a name, a line and whether it is hot, once per thing."""

    def start(self) -> None: ...

    def stop(self) -> None: ...

    def rows(self) -> Sequence[tuple[str, str, int, str, str]]:
        """Up to twelve (label, value, level, icon, event) rows. Level 1 is worth a look;
        the event then tells one reason from the next, so that a cleared one stays cleared."""
        ...

    def opens(self, label: str) -> bool:
        """Whether open_row() shows something on the PC for the row with that label."""
        ...

    def open_row(self, label: str) -> None: ...


class StubInfo:
    def __init__(self) -> None:
        self.on_change: Callable[[], None] | None = None
        self.on_note: Callable[[str, str, bool], None] | None = None

    def start(self) -> None:
        return None

    def stop(self) -> None:
        return None

    def rows(self) -> Sequence[tuple[str, str, int, str, str]]:
        return []

    def opens(self, label: str) -> bool:
        return False

    def open_row(self, label: str) -> None:
        return None


@dataclass(frozen=True)
class GameReport:
    """What the board shows behind the gaming bar."""

    why: str = ""  # at most 80 characters
    # Graphics card, graphics memory, processor, memory: percent of what a game can spare.
    use: tuple[int | None, ...] = (None,) * 4
    last: str = ""  # the game that a verdict would be about, at most 28 characters
    tuned: bool = False  # the limits are not the normal ones


class GameProvider(Protocol):
    on_change: Callable[[], None] | None
    """Set by the app. Call it, from any thread, when state() would differ."""

    def start(self) -> None: ...

    def stop(self) -> None: ...

    def state(self) -> str:
        """ "free", "busy" or "unknown": whether heavy work has the PC."""
        ...

    def report(self) -> GameReport: ...

    def judge(self, verdict: str) -> tuple[str, bool]:
        """Learn from "fine", "lag", "undo" or "reset". Gives a line of at most 80 characters
        that says what changed, and whether it can be undone."""
        ...


class StubGame:
    def __init__(self) -> None:
        self.on_change: Callable[[], None] | None = None

    def start(self) -> None:
        return None

    def stop(self) -> None:
        return None

    def state(self) -> str:
        return "unknown"

    def report(self) -> GameReport:
        return GameReport()

    def judge(self, verdict: str) -> tuple[str, bool]:
        return "Nothing here can learn from that.", False
