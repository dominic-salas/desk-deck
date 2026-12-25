"""Remembers which flagged things were cleared on the board, over restarts.

A flag is a key, such as a row's label, and a mark for what raised it. It stays
cleared for that mark only, so the same failure never comes back and a new one does.
A question's mark is the time it was asked: only a later one is new.
"""

import json
import logging
import math
import os
from pathlib import Path

log = logging.getLogger("deskdeck.flags")

_KEPT = 64
_SAME_ASK = 0.01  # seconds: the saved time is rounded


class Flags:
    def __init__(self, path: Path) -> None:
        self._path = path
        self._cleared: dict[str, str] = {}
        try:
            saved = json.loads(path.read_text(encoding="utf-8"))
            self._cleared = {k: v for k, v in saved.items() if isinstance(v, str)}
        except FileNotFoundError:
            pass
        except (OSError, ValueError, AttributeError) as error:
            log.warning("cleared flags unreadable: %s", type(error).__name__)

    def clear(self, key: str, mark: str) -> None:
        if self._cleared.get(key) == mark:
            return
        self._cleared.pop(key, None)
        self._cleared[key] = mark  # the newest is last
        while len(self._cleared) > _KEPT:
            del self._cleared[next(iter(self._cleared))]
        self._save()

    def cleared(self, key: str, mark: str) -> bool:
        return self._cleared.get(key) == mark

    def answered(self, key: str, asked: float) -> None:
        """Everything asked up to then is dealt with. Never moves back to an earlier time."""
        if asked > 0 and not asked <= self._asked(key):
            self.clear(key, f"{asked:.3f}")

    def _asked(self, key: str) -> float:
        try:
            return float(self._cleared.get(key, "nan"))
        except ValueError:
            return math.nan

    def is_answered(self, key: str, asked: float) -> bool:
        return asked <= self._asked(key) + _SAME_ASK  # false for nan

    def over(self, key: str) -> None:
        """The thing is fine again: the next time is news, even with the same mark."""
        if self._cleared.pop(key, None) is not None:
            self._save()

    def _save(self) -> None:
        try:
            self._path.parent.mkdir(parents=True, exist_ok=True)
            new = self._path.with_suffix(".new")
            new.write_text(json.dumps(self._cleared), encoding="utf-8")
            os.replace(new, self._path)
        except OSError as error:
            log.warning("cleared flags not saved: %s", type(error).__name__)
