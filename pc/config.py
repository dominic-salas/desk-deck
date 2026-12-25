"""Reads config.toml. Everything in it is optional; config.example.toml explains each part."""

import re
import tomllib
from collections.abc import Collection
from dataclasses import dataclass
from pathlib import Path
from typing import Any
from urllib.parse import urlsplit

# As in kInfoIconKeys, firmware/lib/core/src/model.h.
ICONS = (
    "printer globe app model disk server film warning backup cube ai temp check stop clock gpu"
).split()
MAX_SOURCES = 16  # rows the board keeps

# Windows virtual keys by the name used in config.toml.
HELD = {"ctrl": 0x11, "shift": 0x10, "alt": 0x12, "win": 0x5B}
NAMED = {
    "space": 0x20, "tab": 0x09, "enter": 0x0D, "esc": 0x1B, "insert": 0x2D, "delete": 0x2E,
    "home": 0x24, "end": 0x23, "pageup": 0x21, "pagedown": 0x22, "up": 0x26, "down": 0x28,
    "left": 0x25, "right": 0x27, "pause": 0x13,
}  # fmt: skip
KEYS = {
    **{chr(code): code for code in range(0x30, 0x3A)},
    **{chr(code).lower(): code for code in range(0x41, 0x5B)},
    **{f"f{n}": 0x6F + n for n in range(1, 25)},
    **NAMED,
}


class ConfigError(Exception):
    """What is wrong, in words for the person who wrote the file."""


@dataclass(frozen=True)
class Source:
    id: str
    name: str
    icon: str = "ai"
    url: str = ""  # opened in the browser by a tap on the board
    server: str = ""  # an LLM server to watch
    listen: int = 0  # the port that programs use in place of the server's own


@dataclass(frozen=True)
class Limits:
    """What other work may take before a game would suffer. The defaults are estimates."""

    graphics_percent: float = 20.0  # of the whole card: about one frame in five
    processor_percent: float = 33.0
    game_graphics_gb: float = 7.0  # what a game wants for itself, as at 1440p
    game_memory_gb: float = 8.0


@dataclass(frozen=True)
class Config:
    port: int = 8765
    settle: float = 2.0
    sources: tuple[Source, ...] = ()
    disks: tuple[str, ...] = ()  # empty: every fixed drive
    heavy: tuple[str, ...] = ()
    flip: bool | None = None  # None: leave the board as it is
    limits: Limits = Limits()
    unsure_after: float = 120.0  # minutes without a word from an AI at work, 0 for never
    song: bool = True
    hotkey: tuple[int, ...] = (0x5B, 0x44)  # virtual keys: Windows + D, the desktop


def load(path: Path) -> Config:
    if not path.exists():
        return Config()
    try:
        # utf-8-sig, because Notepad and PowerShell may put a mark in front
        return parse(tomllib.loads(path.read_text(encoding="utf-8-sig")))
    except (tomllib.TOMLDecodeError, UnicodeDecodeError) as error:
        raise ConfigError(f"config.toml cannot be read: {error}") from None


def parse(data: dict[str, Any]) -> Config:
    _only(data, ("ai", "pc", "game", "board"), "the file")
    ai, pc, game, board = (_table(data, name) for name in ("ai", "pc", "game", "board"))
    _only(ai, ("port", "settle_seconds", "unsure_after_minutes", "source"), "[ai]")
    _only(pc, ("disks", "heavy_programs"), "[pc]")
    _only(board, ("flip", "hotkey", "song"), "[board]")
    listed = ai.get("source", [])
    if not isinstance(listed, list) or not all(isinstance(s, dict) for s in listed):
        raise ConfigError("write each AI under its own [[ai.source]]")
    if len(listed) > MAX_SOURCES:
        raise ConfigError(f"the board has room for {MAX_SOURCES} AIs")
    port = _port(ai.get("port", Config.port), "[ai] port")
    sources = tuple(_source(entry) for entry in listed)
    _different([s.id for s in sources], "id")
    _different([port, *(s.listen for s in sources if s.listen)], "port")
    settle = ai.get("settle_seconds", Config.settle)
    if type(settle) not in (int, float) or not 0 <= settle <= 600:
        raise ConfigError("[ai] settle_seconds is a number from 0 to 600")
    unsure = ai.get("unsure_after_minutes", Config.unsure_after)
    if type(unsure) not in (int, float) or not 0 <= unsure <= 10_000:
        raise ConfigError("[ai] unsure_after_minutes is a number from 0 to 10000")
    song = board.get("song", Config.song)
    if type(song) is not bool:
        raise ConfigError("[board] song is true or false")
    flip = board.get("flip")
    if flip is not None and type(flip) is not bool:
        raise ConfigError("[board] flip is true or false")
    return Config(
        port,
        float(settle),
        sources,
        tuple(_disk(d) for d in _strings(pc, "disks")),
        _strings(pc, "heavy_programs"),
        flip,
        _limits(game),
        float(unsure),
        song,
        _hotkey(board.get("hotkey", "win+d")),
    )


def _limits(table: dict[str, Any]) -> Limits:
    most = {
        "graphics_percent": 100,
        "processor_percent": 100,
        "game_graphics_gb": 256,
        "game_memory_gb": 1024,
    }
    _only(table, most, "[game]")
    for name, value in table.items():
        if type(value) not in (int, float) or not 0 < value <= most[name]:
            raise ConfigError(f"[game] {name} is a number above 0, up to {most[name]}")
    return Limits(**{name: float(value) for name, value in table.items()})


def _hotkey(value: object) -> tuple[int, ...]:
    """The virtual keys of a shortcut such as "ctrl+shift+m", held in that order."""
    if value == "":
        return ()
    names = [part.strip() for part in value.lower().split("+")] if isinstance(value, str) else []
    held, last = names[:-1], names[-1] if names else ""
    key = KEYS.get(last)
    if key is None or len(set(held)) != len(held) or not all(name in HELD for name in held):
        raise ConfigError(
            '[board] hotkey is a shortcut such as "ctrl+shift+m": ctrl, shift, alt or win, '
            "then one letter, digit, f1 to f24 or " + ", ".join(NAMED)
        )
    return (*(HELD[name] for name in held), key)


def _source(entry: dict[str, Any]) -> Source:
    source_id = entry.get("id")
    if not isinstance(source_id, str) or not re.fullmatch(r"[A-Za-z0-9_-]{1,32}", source_id):
        raise ConfigError("each [[ai.source]] needs an id of 1 to 32 letters, digits, - or _")
    where = f"the AI {source_id!r}"
    _only(entry, ("id", "name", "icon", "url", "server", "listen"), where)
    name = entry.get("name", source_id)
    if not isinstance(name, str) or not name.strip():
        raise ConfigError(f"{where}: name is text")
    icon = entry.get("icon", "ai")
    if icon not in ICONS:
        raise ConfigError(f"{where}: icon is one of {', '.join(ICONS)}")
    url, server = entry.get("url", ""), entry.get("server", "")
    if url:
        _web(url, ("http", "https"), f"{where}: url")
    if bool(server) != ("listen" in entry):
        raise ConfigError(f"{where}: server and listen go together")
    listen = 0
    if server:
        parts = _web(server, ("http",), f"{where}: server")
        if parts.path not in ("", "/") or parts.query:
            raise ConfigError(f"{where}: server is only http://address:port, without a path")
        listen = _port(entry["listen"], f"{where}: listen")
        if parts.hostname in ("127.0.0.1", "localhost") and parts.port == listen:
            raise ConfigError(f"{where}: listen must differ from the server's own port")
    return Source(source_id, name.strip(), icon, url, server, listen)


def _web(value: object, schemes: Collection[str], where: str) -> Any:
    try:
        parts = urlsplit(value if isinstance(value, str) else "")
        good = parts.scheme in schemes and parts.hostname and parts.port != 0
    except ValueError:
        good = False
    if not good:
        raise ConfigError(f"{where} starts with {' or '.join(s + '://' for s in schemes)}")
    return parts


def _port(value: object, where: str) -> int:
    if type(value) is not int or not 1024 <= value <= 65535:
        raise ConfigError(f"{where} is a number from 1024 to 65535")
    return value


def _disk(value: str) -> str:
    if not re.fullmatch(r"[A-Za-z]:?\\?", value):
        raise ConfigError('[pc] disks is a list such as ["C", "D"]')
    return value[0].upper()


def _table(data: dict[str, Any], name: str) -> dict[str, Any]:
    table = data.get(name, {})
    if not isinstance(table, dict):
        raise ConfigError(f"{name} is a section, written [{name}]")
    return table


def _strings(table: dict[str, Any], name: str) -> tuple[str, ...]:
    values = table.get(name, [])
    if not isinstance(values, list) or not all(isinstance(v, str) and v for v in values):
        raise ConfigError(f'[pc] {name} is a list of texts, such as ["one", "two"]')
    return tuple(values)


def _only(table: dict[str, Any], known: Collection[str], where: str) -> None:
    for name in table:
        if name not in known:
            raise ConfigError(f"{where} has no setting {name!r}; it has {', '.join(known)}")


def _different(values: Collection[object], what: str) -> None:
    if len(set(values)) != len(values):
        raise ConfigError(f"two AIs use the same {what}")
