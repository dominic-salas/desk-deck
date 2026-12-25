"""Whether a game started now would lose many frames: "free", "busy" or "unknown".

Adds up what everything but Windows and the game itself takes of the graphics card, its
memory, the processor and the memory, and holds each sum against a limit. A game never makes
it busy, however hard it works. The limits come from config.toml and can be corrected after
a game (judge). Everything is read-only, and no process is opened but Python's own, for its
command line.
"""

import contextlib
import ctypes
import json
import logging
import math
import os
import re
import struct
import threading
import time
from collections import deque
from collections.abc import Callable, Sequence
from ctypes import wintypes
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Protocol

import psutil

from config import Limits
from provider import GameReport

log = logging.getLogger(__name__)

SAMPLE_SECONDS = 1.0  # between looks at the graphics card
POLL_SAMPLES = 5  # looks in one poll
WINDOW = 6  # polls averaged: 30 s
STALE_AFTER = 30.0  # seconds without a finished poll before the answer is "unknown"
HOLD = 90.0  # seconds it stays busy, so as not to flicker
# A load this far over its limit counts even if it is on only now and then: short hitches
# are what a player feels most.
BURST = 1.75

GPU, VRAM, CPU, RAM = range(4)
GB = 1e9
LEAST_VRAM, LEAST_RAM = 0.5, 3.0  # GB the rest may hold however full it is
IDLE_VRAM = 0.5  # what a program holds without using the card can be moved out of the way
FREE_RAM = 5.0  # GB: with less than this left, any game would have to wait for memory
SHORT_JOBS = 1.0  # threads; less than this unaccounted for is the clocks not agreeing
LOW_PRIORITY = 0.5  # Windows runs the game first, but they still share cores

MOST, LEAST = 2.5, 0.4  # how far verdicts can move a limit
SESSION = 120.0  # seconds before a game counts as played
ASK_WITHIN = 3600.0  # seconds after a game that a verdict is still about it
MATTERS = 0.25  # of its limit: less than this cannot be why a game lagged

_NOBODY = ""  # what is short of free memory
_WINDOWS = {"dwm.exe", "csrss.exe", "explorer.exe", "memcompression", "registry", "secure system"}
_WORKERS = {
    "python.exe": "A Python job",
    "pythonw.exe": "A Python job",
    "ffmpeg.exe": "A video job",
    "ollama.exe": "The local AI",
    "ollama_llama_server.exe": "The local AI",
    "llama-server.exe": "The local AI",
}
# In front and heavy on graphics, yet not games.
_NOT_GAMES = re.compile(
    r"(chrome|msedge|firefox|blender|resolve|obs64|code|claude|wallpaper\w*|spotify|discord|"
    r"adobe .*|afterfx|photoshop|lightroom|unity|unrealeditor|vlc|mpv)\.exe"
)
_GAME_FOLDERS = re.compile(
    r"\\(?:steamapps\\common|riot games|xboxgames|epic games|ea games|"
    r"gog galaxy\\games|gog games|ubisoft game launcher\\games)\\([^\\]+)\\"
)
# Java itself is named, not Minecraft: the Microsoft one runs from the package's number.
_MINECRAFT = ("minecraft", "microsoft.4297127d64ec6", "prismlauncher", "modrinth", "multimc")
_LAUNCHERS = ("wallpaper_engine", "riot client", "launcher", "steamworks shared")
_GAME_FILES = {
    "marvel-win64-shipping.exe": "Marvel Rivals",
    "deadlock.exe": "Deadlock",
    "project8.exe": "Deadlock",
    "league of legends.exe": "League of Legends",
    "valorant-win64-shipping.exe": "Valorant",
    "minecraft.windows.exe": "Minecraft",
}
_GAME_NAMES = {
    "marvelrivals": "Marvel Rivals",
    "call of duty hq": "Call of Duty",
    "valorant": "Valorant",
    "counter-strike global offensive": "Counter-Strike",
    "league of legends (pbe)": "League of Legends",
}


@dataclass(frozen=True)
class Proc:
    pid: int
    ppid: int
    created: float
    name: str
    cpu: float  # seconds of processor time so far
    memory: float = 0.0  # GB of its own
    low: bool = False  # below normal priority


# Windows' SYSTEM_PROCESS_INFORMATION: offset of the next one, private memory, creation, user
# and kernel time, name length and address, priority, process id and parent id. Unpacked with
# struct, which costs far less than ctypes fields across hundreds of processes.
_ENTRY = struct.Struct("<I4xq16xqqqH6xQi4xQQ")
_NORMAL_PRIORITY = 8
_names: dict[tuple[int, int], str] = {}


def snapshot() -> list[Proc]:
    """Every process in one call, with no handle opened on any of them."""
    query = ctypes.WinDLL("ntdll").NtQuerySystemInformation
    size, needed = 1 << 20, wintypes.ULONG()
    for _ in range(5):
        buffer = ctypes.create_string_buffer(size)
        status = query(5, buffer, size, ctypes.byref(needed))  # 5: process information
        if status == 0:
            break
        size = max(size * 2, needed.value + 65536)
    else:
        raise OSError("process list not readable")
    found, offset, names = [], 0, {}
    while True:
        entry = _ENTRY.unpack_from(buffer, offset)
        step, memory, created, user, kernel, length, text, priority, pid, ppid = entry
        if pid > 4:  # not the idle and system processes
            key = (pid, created)
            name = _names.get(key)
            if name is None:
                name = ctypes.wstring_at(text, length // 2) if text else ""
            names[key] = name
            cpu = (user + kernel) / 1e7
            low = priority < _NORMAL_PRIORITY
            found.append(Proc(pid, ppid, created / 1e7, name, cpu, memory / GB, low))
        if not step:
            _names.clear()
            _names.update(names)
            return found
        offset += step


class _Name(ctypes.Structure):
    _fields_ = [
        ("length", wintypes.USHORT),
        ("size", wintypes.USHORT),
        ("text", ctypes.c_void_p),
    ]


class _ImageOf(ctypes.Structure):
    _fields_ = [("pid", ctypes.c_void_p), ("name", _Name)]


_drives: dict[str, str] = {}


def image_path(pid: int) -> str:
    """A program's file, from Windows' own list: the program itself is not touched."""
    text = ctypes.create_unicode_buffer(1024)
    ask = _ImageOf(pid, _Name(0, ctypes.sizeof(text), ctypes.addressof(text)))
    query = ctypes.WinDLL("ntdll").NtQuerySystemInformation
    if query(88, ctypes.byref(ask), ctypes.sizeof(ask), None):  # 88: the image of a process id
        return ""
    path: str = ctypes.wstring_at(text, ask.name.length // 2)
    device = "\\".join(path.split("\\")[:3])
    if device not in _drives:
        target = ctypes.create_unicode_buffer(512)
        for letter in "CDEFGHIJKLMNOPQRSTUVWXYZAB":
            if ctypes.windll.kernel32.QueryDosDeviceW(f"{letter}:", target, 512):
                _drives[target.value] = f"{letter}:"
        _drives.setdefault(device, device)
    return _drives[device] + path[len(device) :]


def process_details(pid: int, name: str) -> tuple[str, list[str]]:
    """The program's path, and its command line if it is Python."""
    path = image_path(pid)
    if not name.lower().startswith("python"):
        return path, []
    try:
        return path, psutil.Process(pid).cmdline()
    except psutil.AccessDenied:  # another account's process: never your work
        return path, []


def in_front() -> int:
    """The process id of the window in front, 0 if there is none."""
    user32 = ctypes.WinDLL("user32")
    user32.GetForegroundWindow.restype = wintypes.HWND
    user32.GetWindowThreadProcessId.argtypes = (wintypes.HWND, ctypes.POINTER(wintypes.DWORD))
    pid = wintypes.DWORD()
    user32.GetWindowThreadProcessId(user32.GetForegroundWindow(), ctypes.byref(pid))
    return int(pid.value)


class _Value(ctypes.Structure):
    _fields_ = [
        ("status", wintypes.DWORD),
        ("pad", wintypes.DWORD),
        ("number", ctypes.c_double),
    ]


class _Item(ctypes.Structure):
    _fields_ = [("name", ctypes.c_wchar_p), ("value", _Value)]


class _Counters:
    """What Windows itself counts for each process on the graphics card."""

    _DOUBLE_UNCAPPED = 0x200 | 0x8000
    _MORE_DATA = 0x800007D2
    # Copying and video have engines of their own, which games hardly miss.
    _DRAWING = re.compile(r"pid_(\d+)_.*engtype_(?:3D|Compute|Cuda)")
    _HOLDING = re.compile(r"pid_(\d+)_")

    def __init__(self) -> None:
        self._pdh = ctypes.WinDLL("pdh")
        self._query = ctypes.c_void_p()
        self._check(self._pdh.PdhOpenQueryW(None, 0, ctypes.byref(self._query)))
        try:
            self._busy = self._add(r"\GPU Engine(*)\Utilization Percentage")
            self._held = self._add(r"\GPU Process Memory(*)\Dedicated Usage")
            self._check(self._pdh.PdhCollectQueryData(self._query))  # use is measured from here
        except OSError:
            self.close()
            raise

    def close(self) -> None:
        self._pdh.PdhCloseQuery(self._query)

    @staticmethod
    def _check(status: int) -> None:
        if status:
            raise OSError(f"counter status {status & 0xFFFFFFFF:#x}")

    def _add(self, path: str) -> ctypes.c_void_p:
        counter = ctypes.c_void_p()
        self._check(self._pdh.PdhAddEnglishCounterW(self._query, path, 0, ctypes.byref(counter)))
        return counter

    def read(self) -> tuple[dict[int, float], dict[int, float]]:
        """Percent of the time since the last read, and bytes held, by process id."""
        self._check(self._pdh.PdhCollectQueryData(self._query))
        return self._values(self._busy, self._DRAWING), self._values(self._held, self._HOLDING)

    def _values(self, counter: ctypes.c_void_p, wanted: re.Pattern[str]) -> dict[int, float]:
        size, count = wintypes.DWORD(0), wintypes.DWORD(0)
        fetch = self._pdh.PdhGetFormattedCounterArrayW
        sizes = (ctypes.byref(size), ctypes.byref(count))
        if fetch(counter, self._DOUBLE_UNCAPPED, *sizes, None) & 0xFFFFFFFF != self._MORE_DATA:
            raise OSError("no graphics counters")
        buffer = ctypes.create_string_buffer(size.value)
        self._check(fetch(counter, self._DOUBLE_UNCAPPED, *sizes, buffer))
        found: dict[int, float] = {}
        for item in (_Item * count.value).from_buffer(buffer):
            match = wanted.match(item.name)
            if match and item.value.status <= 1:  # valid, or valid and new
                pid = int(match[1])
                found[pid] = found.get(pid, 0.0) + item.value.number
        return found


@dataclass(frozen=True)
class Card:
    total: float  # GB of graphics memory
    use: dict[int, float]  # percent of the whole card by process id, averaged since the last read
    held: dict[int, float]  # GB of its memory by process id
    unclaimed: float = 0.0  # percent that Windows counted for no process


class CardReader(Protocol):
    def sample(self) -> None: ...

    def read(self) -> Card: ...


class _CardReader:
    """How hard the card works comes from its driver, and whose work it is from Windows: the
    driver's own split blames programs that only wait their turn."""

    def __init__(self) -> None:
        self._nvml: Any = None
        self._device: Any = None
        self._counters: _Counters | None = None
        self._looks: list[float] = []

    def sample(self) -> None:
        try:
            self._sample()
        except Exception:
            self._start_over()
            raise

    def _start_over(self) -> None:
        """Handles from before a driver update or reset never work again."""
        if self._counters:
            self._counters.close()
        if self._nvml:
            with contextlib.suppress(Exception):
                self._nvml.nvmlShutdown()
        self._nvml = self._device = self._counters = None
        self._looks = []

    def _sample(self) -> None:
        if self._nvml is None:
            import pynvml

            pynvml.nvmlInit()
            self._device = pynvml.nvmlDeviceGetHandleByIndex(0)
            self._nvml = pynvml
        if self._counters is None:
            self._counters = _Counters()
        nvml, device = self._nvml, self._device
        # The driver counts busy time. A resting card runs at a tenth of its speed, where
        # playing music looks like a tenth of it in use.
        clock = nvml.nvmlDeviceGetClockInfo(device, nvml.NVML_CLOCK_SM)
        speed = clock / nvml.nvmlDeviceGetMaxClockInfo(device, nvml.NVML_CLOCK_SM)
        self._looks.append(nvml.nvmlDeviceGetUtilizationRates(device).gpu * speed)

    def read(self) -> Card:
        looks, self._looks = self._looks, []
        if not looks or self._counters is None:
            raise OSError("graphics card not sampled")
        try:
            total = self._nvml.nvmlDeviceGetMemoryInfo(self._device).total / GB
            busy, held = self._counters.read()
        except Exception:
            self._start_over()
            raise
        whole, counted = sum(looks) / len(looks), sum(busy.values())
        # Never scaled up: a program that Windows does not count yet, such as a game that has
        # just started, would have its use blamed on the small ones.
        part = min(1.0, whole / max(1e-6, counted))
        return Card(
            total,
            {pid: share * part for pid, share in busy.items() if share > 0},
            {pid: size / GB for pid, size in held.items()},
            max(0.0, whole - counted),
        )


def memory_left() -> float:
    return float(psutil.virtual_memory().available) / GB


def processor_time() -> float:
    """Seconds that all threads together have worked."""
    times = psutil.cpu_times()
    return float(times.user + times.system)


@dataclass
class Load:
    """What the background takes of one thing, by who takes it, and what it may take."""

    limit: float = 1.0
    by: dict[str, float] = field(default_factory=dict)

    def add(self, who: str, amount: float) -> None:
        self.by[who] = self.by.get(who, 0.0) + amount

    @property
    def used(self) -> float:
        return sum(self.by.values())


@dataclass
class Played:
    name: str
    since: float
    seen: float
    ratios: list[float] = field(default_factory=lambda: [0.0] * 4)  # summed over its polls
    polls: int = 0
    judged: bool = False
    noted: bool = False

    def mean(self) -> list[float]:
        return [ratio / max(1, self.polls) for ratio in self.ratios]


class GameReady:
    def __init__(
        self,
        folder: Path | None = None,
        heavy: Sequence[str] = (),
        limits: Limits | None = None,
        clock: Callable[[], float] = time.monotonic,
        processes: Callable[[], list[Proc]] = snapshot,
        details: Callable[[int, str], tuple[str, list[str]]] = process_details,
        card: CardReader | None = None,
        left: Callable[[], float] = memory_left,
        front: Callable[[], int] = in_front,
        image: Callable[[int], str] = image_path,
        worked: Callable[[], float] = processor_time,
        threads: int | None = None,
    ) -> None:
        self.on_change: Callable[[], None] | None = None
        self._folder = folder
        self._heavy = tuple(name.lower().removesuffix(".exe") for name in heavy if name)
        self._limits = limits or Limits()
        self._clock = clock
        self._processes = processes
        self._details = details
        self._card = card or _CardReader()
        self._left = left
        self._front = front
        self._image = image
        self._worked = worked
        self._worked_at = 0.0
        self._threads = threads or os.cpu_count() or 8
        self._known: dict[tuple[int, float], tuple[str, list[str]]] = {}
        self._cpu: dict[tuple[int, float], float] = {}
        self._own: dict[tuple[int, float], str] = {}
        self._games: dict[tuple[int, float], str] = {}  # what turned out to be one
        self._read_at: float | None = None
        self._polled_at = 0.0  # when the last complete poll ended
        self._window: deque[list[Load]] = deque(maxlen=WINDOW)
        self._state = "unknown"
        self._over_at = -math.inf
        self._lock = threading.Lock()  # what a verdict reads and changes
        self._report = GameReport("Still looking")
        self._ratios = [0.0] * 4
        self._played: Played | None = None
        self._playing = False  # it was running at the last look
        self._factors = [1.0] * 4  # what the verdicts made of each limit
        self._undo: list[tuple[list[float], Played | None]] = []  # and the game it judged
        self._load_factors()
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None

    def start(self) -> None:
        self._stop.clear()
        self._thread = threading.Thread(target=self._run, name="game-ready", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        if self._thread:
            self._thread.join(3)
            self._thread = None

    def state(self) -> str:
        """The last answer, or "unknown" if polling has stopped finishing."""
        if self._clock() - self._polled_at > STALE_AFTER:
            return "unknown"
        return self._state

    def report(self) -> GameReport:
        if self._window and self._clock() - self._polled_at > STALE_AFTER:
            return GameReport("Checking what is running takes too long.")
        return self._report

    def _run(self) -> None:
        while not self._stop.is_set():
            for _ in range(POLL_SAMPLES):
                try:
                    self._card.sample()
                except Exception as exc:  # read() then says so
                    log.debug("card not sampled: %s", type(exc).__name__)
                if self._stop.wait(SAMPLE_SECONDS):
                    return
            self.poll()

    # ---- judging ----

    def poll(self) -> None:
        """Look once and move the state on."""
        unread: list[str] = []
        loads: list[Load] | None = None
        try:
            loads = self._look(unread)
        except Exception as exc:  # whatever fails, the answer is "unknown", never "free"
            log.debug("look failed: %s", type(exc).__name__)
            unread.append("programs")
        before = (self._state, self._report)
        with self._lock:
            if unread:  # what could not be read must not pass for unused
                self._window.clear()
            elif loads:
                self._window.append(loads)
            self._settle(unread)
            self._count_played()
        self._polled_at = self._clock()  # last: until then a stalled answer stays unknown
        if (self._state, self._report) == before:
            return
        if self._state != before[0]:
            log.info("%s: %s", self._state, self._report.why)
        if self.on_change:
            try:
                self.on_change()
            except Exception as exc:
                log.warning("callback failed: %s", type(exc).__name__)

    def _ratio(self, kind: int) -> float:
        """How much of its limit one load takes: 1 is where a game would suffer."""
        parts = [loads[kind].used / loads[kind].limit for loads in self._window]
        burst = sorted(parts)[-2] if len(parts) > 1 else 0.0
        return max(sum(parts) / WINDOW, burst / BURST) / self._factors[kind]

    def _count_played(self) -> None:
        played = self._played
        if played and self._playing and self._window and not played.judged:
            played.polls += 1
            for kind in range(4):  # against the normal limits: a verdict may move them meanwhile
                played.ratios[kind] += self._ratios[kind] * self._factors[kind]

    def _settle(self, unread: list[str]) -> None:
        now = self._clock()
        self._ratios = [self._ratio(kind) for kind in range(4)]
        top = max(range(4), key=self._ratios.__getitem__)
        worst = self._ratios[top]
        if worst >= 1:
            self._over_at = now
        held = self._state == "busy" and now - self._over_at < HOLD
        if worst >= 1 or held:
            state = "busy"
        elif unread:
            state = "unknown"
        elif len(self._window) == WINDOW:
            state = "free"
        else:
            state = "unknown"
        if worst >= 1:
            why = self._sentence(top)
        elif state == "busy" and unread:
            why = f"It was busy just now. Can't read the {unread[0]} at the moment."
        elif state == "busy":
            why = "It has just calmed down. Waiting to see if it stays that way."
        elif state == "unknown":
            why = f"Can't read the {unread[0]}." if unread else "Still looking"
        elif worst < MATTERS:
            why = "Nothing heavy is running."
        else:
            why = self._sentence(top)
        use = tuple(
            min(999, 5 * round(20 * ratio)) if self._window else None for ratio in self._ratios
        )
        self._state = state
        self._report = GameReport(why, use, self._asked_about(), self._factors != [1.0] * 4)

    def _sentence(self, kind: int) -> str:
        if kind == RAM and _NOBODY in self._window[-1][RAM].by:
            return "So little memory is free that a game would have to wait for it."
        by: dict[str, float] = {}
        for loads in self._window:
            for who, amount in loads[kind].by.items():
                by[who] = by.get(who, 0.0) + amount / len(self._window)
        who = max(by, key=by.__getitem__, default="Something")
        amount, verb = by.get(who, 0.0), "is"
        if by and amount < 0.75 * sum(by.values()):
            who, amount, verb = f"{who} and others", sum(by.values()), "are"
        if kind == GPU:
            return f"{who} {verb} using {amount:.0f}% of your graphics card."
        if kind == CPU:
            return f"{who} {verb} using {amount:.0f} of {self._threads} processor threads."
        hold = "hold" if verb == "are" else "holds"
        what = "graphics memory" if kind == VRAM else "memory"
        return f"{who} {hold} {amount:.1f} GB of {what}."

    # ---- verdicts ----

    def _asked_about(self) -> str:
        played = self._played
        if not played or played.judged or played.seen - played.since < SESSION:
            return ""
        return played.name if self._clock() - played.seen < ASK_WITHIN else ""

    def judge(self, verdict: str) -> tuple[str, bool]:
        """Learn from "fine" or "lag" about the last game, or about this moment if there was
        none; or "undo" and "reset". Gives what it changed, and whether that can be undone."""
        with self._lock:
            before = self._factors
            line = self._judge(verdict)
            self._save_factors()
            if self._factors != before and self._window:
                self._over_at = -math.inf  # the old limit's word
                self._settle([])
            self._report = GameReport(
                self._report.why,
                self._report.use,
                self._asked_about(),
                self._factors != [1.0] * 4,
            )
            return line, self._factors != before and verdict != "undo"

    def _judge(self, verdict: str) -> str:
        if verdict == "undo":
            if not self._undo:
                return "There is nothing to undo."
            self._factors, judged = self._undo.pop()
            if judged:
                judged.judged = False
            return "Undone. The limits are as they were."
        if verdict == "reset":
            self._change([1.0] * 4, None)
            return "Back to the normal limits."
        name = self._asked_about()
        about = self._played if name else None
        ratios = list(self._ratios)
        if about:
            ratios = [r / f for r, f in zip(about.mean(), self._factors, strict=True)]
            about.judged = True
        self._note(verdict, name, ratios)
        factors = list(self._factors)
        if verdict == "fine":
            over = [kind for kind in range(4) if ratios[kind] >= 1]
            if not over:
                return "Good, that fits. The limits stay as they are."
            for kind in over:
                factors[kind] *= min(1.6, max(1.25, 1.1 * math.sqrt(ratios[kind])))
            movable = [kind for kind in over if self._factors[kind] < MOST]
            top = max(movable or over, key=ratios.__getitem__)
        elif verdict == "lag":
            top = max(range(4), key=ratios.__getitem__)
            if ratios[top] >= 1:
                return "That fits: it was over the limit. Nothing to change."
            if ratios[top] < MATTERS:
                return "Nothing else was using much, so it was the game or the network."
            factors[top] *= max(0.6, min(0.8, math.sqrt(ratios[top])))
        else:
            return "Nothing changed."
        before = self._factors[top]
        self._change([min(MOST, max(LEAST, f)) for f in factors], about)
        if self._factors[top] == before:
            return "That limit is as far as it goes already."
        when = "later" if verdict == "fine" else "sooner"
        if not self._window:
            return f"It turns yellow {when} now."
        return f"It turns yellow {when} now: {self._limit_said(top, before)}."

    def _limit_said(self, kind: int, before: float) -> str:
        base = self._window[-1][kind].limit
        old, new = base * before, base * self._factors[kind]
        if kind == GPU:
            return f"at {new:.0f}% of the graphics card, not {old:.0f}%"
        if kind == CPU:
            return f"at {new:.0f} processor threads, not {old:.0f}"
        what = "graphics memory" if kind == VRAM else "memory"
        return f"at {new:.1f} GB of {what}, not {old:.1f}"

    def _change(self, factors: list[float], judged: Played | None) -> None:
        if factors != self._factors:
            self._undo = [*self._undo[-9:], (self._factors, judged)]
            self._factors = factors

    def _load_factors(self) -> None:
        if not self._folder:
            return
        try:
            saved = json.loads((self._folder / "game_limits.json").read_text(encoding="utf-8"))
            factors = [min(MOST, max(LEAST, float(f))) for f in saved["factors"]]
            if len(factors) == 4 and all(map(math.isfinite, factors)):
                self._factors = factors
        except FileNotFoundError:
            pass
        except (OSError, ValueError, KeyError, TypeError) as exc:
            log.warning("limits not readable: %s", type(exc).__name__)

    def _save_factors(self) -> None:
        if not self._folder:
            return
        path = self._folder / "game_limits.json"
        try:
            path.with_suffix(".tmp").write_text(
                json.dumps({"factors": [round(f, 3) for f in self._factors]}), encoding="utf-8"
            )
            path.with_suffix(".tmp").replace(path)
        except OSError as exc:
            log.warning("limits not saved: %s", type(exc).__name__)

    def _note(self, kind: str, game: str, ratios: list[float], minutes: int = 0) -> None:
        """One line for later tuning. Kept on this PC."""
        if not self._folder:
            return
        line = {
            "at": int(time.time()),
            "kind": kind,
            "game": game,
            "minutes": minutes,
            "use": [round(r, 2) for r in ratios],
            "factors": [round(f, 3) for f in self._factors],
        }
        try:
            with (self._folder / "games.jsonl").open("a", encoding="utf-8") as file:
                file.write(json.dumps(line) + "\n")
        except OSError as exc:
            log.warning("game not noted: %s", type(exc).__name__)

    # ---- looking ----

    def _who(self, proc: Proc) -> str:
        """Which heavy program this is, by itself rather than by its parents."""
        key = (proc.pid, proc.created)
        if key not in self._own:
            self._own[key] = self._match(proc)
        return self._own[key]

    def _match(self, proc: Proc) -> str:
        _, command = self._known.get((proc.pid, proc.created), ("", []))
        name = proc.name.lower().removesuffix(".exe")
        scripts = {os.path.basename(part).lower().removesuffix(".py") for part in command[1:4]}
        for heavy in self._heavy:
            if name == heavy or heavy in scripts:
                return _tidy(heavy)
        return ""

    def game_in_front(self) -> bool:
        """Also when Windows does not say what it is, so that a game is never opened to find out."""
        pid = self._front()
        path = self._image(pid)
        return not path or any(key[0] == pid for key in list(self._games)) or bool(_game_at(path))

    def _game(self, proc: Proc, use: float, front: int) -> str:
        """The game's name if this is one: by its file, or by drawing hard while in front."""
        key = (proc.pid, proc.created)
        if key in self._games:
            return self._games[key]
        name = proc.name.lower()
        found = _game_at(self._known.get(key, ("", []))[0] or proc.name)
        if not found and proc.pid == front and use >= 25 and not _NOT_GAMES.fullmatch(name):
            found = "Minecraft" if name.startswith("java") else _tidy(proc.name)
        if found:
            self._games[key] = found[:28]
        return self._games.get(key, "")

    def _look(self, unread: list[str]) -> list[Load] | None:
        """What the background takes now. None the first time: use is measured between looks."""
        procs = {p.pid: p for p in self._processes()}
        now = self._clock()
        elapsed = now - self._read_at if self._read_at is not None else 0.0
        known, cpu, cores = {}, {}, {}
        for p in procs.values():
            key = (p.pid, p.created)
            if key in self._known:
                known[key] = self._known[key]
            else:
                try:
                    known[key] = self._details(p.pid, p.name)
                except (psutil.Error, OSError):  # gone since the list was made
                    continue
            cpu[key] = p.cpu
            if elapsed > 0:  # a process new since the last read has all its time in between
                cores[p.pid] = max(0.0, p.cpu - self._cpu.get(key, 0.0)) / elapsed
        first = self._read_at is None
        self._known, self._cpu, self._read_at = known, cpu, now
        worked = self._worked()
        # Programs that came and went since the last look, as in a build.
        gone = (worked - self._worked_at) / elapsed - sum(cores.values()) if elapsed > 0 else 0.0
        self._worked_at = worked
        self._own = {key: own for key, own in self._own.items() if key in known}
        self._games = {key: game for key, game in self._games.items() if key in known}
        try:
            card = self._card.read()
        except Exception as exc:
            log.debug("graphics card not readable: %s", type(exc).__name__)
            card = None
            unread.append("graphics card")
        try:
            left = self._left()
        except Exception as exc:
            log.debug("memory not readable: %s", type(exc).__name__)
            left = math.inf
            unread.append("memory")
        if first:
            return None
        return self._add_up(procs, cores, card, left, gone)

    def _add_up(
        self,
        procs: dict[int, Proc],
        cores: dict[int, float],
        card: Card | None,
        left: float,
        gone: float,
    ) -> list[Load]:
        families: dict[int, str] = {}

        def family(p: Proc) -> str:
            if p.pid not in families:
                families[p.pid] = ""  # stops a loop of reused ids
                parent = procs.get(p.ppid)
                own = self._who(p)
                if not own and parent and parent.created <= p.created:
                    own = family(parent)
                families[p.pid] = own
            return families[p.pid]

        loads = [Load() for _ in range(4)]
        front = self._front()
        windows_holds = 0.0
        playing: dict[str, float] = {}
        for p in procs.values():
            name = p.name.lower()
            use = card.use.get(p.pid, 0.0) if card else 0.0
            held = card.held.get(p.pid, 0.0) if card else 0.0
            if name in _WINDOWS:
                windows_holds += held
                continue
            own = family(p) or _WORKERS.get(name, "")
            game = "" if own else self._game(p, use, front)
            if game:
                left += p.memory  # it has already taken what the rest must leave it
                playing[game] = max(playing.get(game, 0.0), use, held)
                continue
            who = own or _tidy(p.name)
            loads[GPU].add(who, use)
            loads[VRAM].add(who, held if use >= 0.5 else held * IDLE_VRAM)
            loads[CPU].add(who, cores.get(p.pid, 0.0) * (LOW_PRIORITY if p.low else 1.0))
            if own:
                loads[RAM].add(who, p.memory)
        if not playing:  # else it may be the game's
            loads[GPU].add("Something", card.unclaimed if card else 0.0)
            loads[CPU].add("A row of short jobs", gone if gone >= SHORT_JOBS else 0.0)
        loads[GPU].limit = self._limits.graphics_percent
        loads[CPU].limit = self._threads * self._limits.processor_percent / 100
        if card:
            spare = card.total - windows_holds - self._limits.game_graphics_gb
            loads[VRAM].limit = max(LEAST_VRAM, spare)
        loads[RAM].limit = max(LEAST_RAM, left + loads[RAM].used - self._limits.game_memory_gb)
        if left < FREE_RAM:
            loads[RAM].add(_NOBODY, FREE_RAM - left)
        # Its launcher or a helper alone is not a game being played.
        with self._lock:
            self._follow(next((g for g, much in playing.items() if much >= 0.4), ""))
        return loads

    def _follow(self, game: str) -> None:
        """Keep the game being played, or the last one."""
        now, played = self._clock(), self._played
        self._playing = bool(game)
        if game:
            if not played or played.name != game or now - played.seen > 2 * STALE_AFTER:
                self._played = played = Played(game, now, now)
            played.seen = now
        elif played and not played.noted and now - played.seen > 2 * STALE_AFTER:
            played.noted = True
            if played.seen - played.since >= SESSION:
                minutes = round((played.seen - played.since) / 60)
                self._note("game", played.name, played.mean(), minutes)


def _game_at(path: str) -> str:
    """The name of the game that this file is, or nothing."""
    path = path.lower()
    name = path.rpartition("\\")[2]
    if name in _GAME_FILES:
        return _GAME_FILES[name]
    folder = _GAME_FOLDERS.search(path)
    if folder and not any(part in path for part in _LAUNCHERS):
        return _GAME_NAMES.get(folder[1]) or folder[1].title()
    if re.fullmatch(r"cod([-\d][-\w]*)?\.exe", name):
        return "Call of Duty"
    java = name.startswith("java") and any(part in path for part in _MINECRAFT)
    return "Minecraft" if java else ""


def _tidy(name: str) -> str:
    stem = re.sub(r"(-win64-shipping)?\.exe$", "", name, flags=re.IGNORECASE)
    return (stem[:1].upper() + stem[1:])[:28]
