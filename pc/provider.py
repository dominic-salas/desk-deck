"""What the app needs from its sources: AI flags, information rows and whether it is busy."""

from collections.abc import Callable, Sequence
from dataclasses import dataclass
from typing import Protocol


@dataclass(frozen=True)
class Session:
    id: str  # at most 8 characters
    name: str
    state: str  # "need", "fail", "work", "done" or "idle"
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


class GameProvider(Protocol):
    on_change: Callable[[], None] | None
    """Set by the app. Call it, from any thread, when state() would differ."""

    def start(self) -> None: ...

    def stop(self) -> None: ...

    def state(self) -> str:
        """ "free", "busy" or "unknown": whether heavy work has the PC."""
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
