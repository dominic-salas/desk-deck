"""Play, back and skip through Windows' own media controls, which say whether it worked.
A media key says nothing, and is dropped while an administrator's window is in front."""

import logging
import threading
from collections.abc import Callable
from dataclasses import dataclass
from typing import Any

log = logging.getLogger("deskdeck.media")

_LOOK_EVERY = 1.0  # seconds
_PLAYING = 4  # as Windows counts them
_ANSWER_WITHIN = 1.0  # seconds; the board waits 1.5

_CALLS = {
    "play": "try_toggle_play_pause_async",
    "back": "try_skip_previous_async",
    "skip": "try_skip_next_async",
}


def _session() -> Any:
    """What the media keys would go to, or None if nothing plays or is paused."""
    from winrt.windows.media.control import (
        GlobalSystemMediaTransportControlsSessionManager as Manager,
    )

    return Manager.request_async().get().get_current_session()


def control(key: str, session: Callable[[], Any] = _session) -> bool | None:
    """Whether the player took it. None if Windows knows of no player."""
    # Without an answer in time it may still happen, so a media key must not follow.
    answer: list[bool | None] = [False]

    def ask() -> None:
        try:
            player = session()
            answer[0] = bool(getattr(player, _CALLS[key])().get()) if player else None
        except Exception:  # a player may fail in any way; the media key is then tried
            answer[0] = None

    # A player that hangs must not hold up the deck.
    thread = threading.Thread(target=ask, name="media", daemon=True)
    thread.start()
    thread.join(_ANSWER_WITHIN)
    return answer[0]


@dataclass(frozen=True)
class Song:
    """What is on, playing or paused. Without a player all of it is empty."""

    playing: bool = False
    title: str = ""
    artist: str = ""


def now_on(session: Callable[[], Any] = _session) -> Song:
    player = session()
    if not player:
        return Song()
    playing = int(player.get_playback_info().playback_status) == _PLAYING
    try:
        said = player.try_get_media_properties_async().get()
        return Song(playing, str(said.title or "").strip(), str(said.artist or "").strip())
    except Exception:  # between two songs a player may have nothing to say
        return Song(playing)


class PlayingWatch:
    """Calls on_change whenever the song changes, or starts or stops."""

    def __init__(
        self, on_change: Callable[[Song], None], look: Callable[[], Song] = now_on
    ) -> None:
        self._on_change = on_change
        self._look = look
        self._now = Song()
        self._readable = True
        self._stop = threading.Event()

    def start(self) -> None:
        threading.Thread(target=self._run, name="playing", daemon=True).start()

    def stop(self) -> None:
        self._stop.set()

    def look(self) -> None:
        try:
            now = self._look()
            self._readable = True
        except Exception as error:
            now = Song()
            if self._readable:  # once, not every second
                log.warning("player not read: %s", type(error).__name__)
            self._readable = False
        if now != self._now:
            self._now = now
            self._on_change(now)

    def _run(self) -> None:
        while not self._stop.is_set():
            self.look()
            self._stop.wait(_LOOK_EVERY)
