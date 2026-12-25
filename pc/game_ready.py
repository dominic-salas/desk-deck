"""Whether this PC is free for gaming: "free", "busy" or "unknown".

Busy means heavy work is running here: a program named in config.toml that is working hard,
a loaded local model, or Python on the GPU. Programs are told apart by which program they
are and what started them, never by total load, so a game cannot make it busy.
Everything is read-only and needs no elevated rights.
"""

import ctypes
import http.client
import json
import logging
import os
import struct
import threading
import time
from collections.abc import Callable, Sequence
from ctypes import wintypes
from dataclasses import dataclass
from typing import Any

import psutil

log = logging.getLogger(__name__)

POLL_SECONDS = 5.0
BUSY_AFTER = 10.0
FREE_AFTER = 60.0
STALE_AFTER = 30.0  # seconds without a finished poll before the answer is "unknown"
CORES = 1.2  # processor cores kept busy by one program and its children: above playing a video
GPU_PERCENT = 25
ENCODER_PERCENT = 5
MODEL_BYTES = 500_000_000  # a loaded model smaller than this leaves the GPU to the game
OLLAMA_AT = ("127.0.0.1", 11434)
LOCAL_AI = "local AI"  # the family of Ollama and llama.cpp


@dataclass(frozen=True)
class Proc:
    pid: int
    ppid: int
    created: float
    name: str
    cpu: float  # seconds of processor time so far


# The start of Windows' SYSTEM_PROCESS_INFORMATION: offset of the next one, creation, user and
# kernel time, name length and address, process id and parent id. Unpacked with struct, which
# costs far less than ctypes fields across hundreds of processes.
_ENTRY = struct.Struct("<I28xqqqH6xQ8xQQ")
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
        step, created, user, kernel, length, text, pid, ppid = _ENTRY.unpack_from(buffer, offset)
        if pid > 4:  # not the idle and system processes
            key = (pid, created)
            name = _names.get(key)
            if name is None:
                name = ctypes.wstring_at(text, length // 2) if text else ""
            names[key] = name
            found.append(Proc(pid, ppid, created / 1e7, name, (user + kernel) / 1e7))
        if not step:
            _names.clear()
            _names.update(names)
            return found
        offset += step


def process_details(pid: int) -> tuple[str, list[str]]:
    """The program's path, and its command line if it is Python."""
    process = psutil.Process(pid)
    try:
        path = process.exe()
        python = os.path.basename(path).lower().startswith("python")
        return path, process.cmdline() if python else []
    except psutil.AccessDenied:  # another account's process: never heavy work of yours
        return "", []


class _GpuReader:
    """Each process's share of the GPU and its video encoder since the last read."""

    def __init__(self) -> None:
        self._nvml: Any = None
        self._since = 0

    def __call__(self) -> dict[int, tuple[int, int]]:
        if self._nvml is None:
            import pynvml

            pynvml.nvmlInit()
            self._nvml = pynvml
            self._since = int((time.time() - POLL_SECONDS) * 1_000_000)
        nvml = self._nvml
        found: dict[int, tuple[int, int]] = {}
        for index in range(nvml.nvmlDeviceGetCount()):
            device = nvml.nvmlDeviceGetHandleByIndex(index)
            try:
                samples = nvml.nvmlDeviceGetProcessUtilization(device, self._since)
            except nvml.NVMLError_NotFound:  # nothing used it
                continue
            for s in samples:
                sm, enc = found.get(s.pid, (0, 0))
                # Out-of-range values are the driver's way of saying it does not know.
                found[s.pid] = (
                    max(sm, s.smUtil if s.smUtil <= 100 else 0),
                    max(enc, s.encUtil if s.encUtil <= 100 else 0),
                )
        self._since = int(time.time() * 1_000_000)
        return found


def ollama_models() -> list[dict[str, Any]]:
    # Plain http.client: urllib would set up TLS certificates on every call.
    connection = http.client.HTTPConnection(*OLLAMA_AT, timeout=2)
    try:
        connection.request("GET", "/api/ps")
        reply = connection.getresponse()
        if reply.status != 200:
            raise OSError(f"status {reply.status}")
        return list(json.loads(reply.read(1_000_000))["models"])
    finally:
        connection.close()


class GameReady:
    def __init__(
        self,
        heavy: Sequence[str] = (),
        clock: Callable[[], float] = time.monotonic,
        processes: Callable[[], list[Proc]] = snapshot,
        details: Callable[[int], tuple[str, list[str]]] = process_details,
        gpu: Callable[[], dict[int, tuple[int, int]]] | None = None,
        ollama: Callable[[], list[dict[str, Any]]] = ollama_models,
    ) -> None:
        self.on_change: Callable[[], None] | None = None
        self._heavy = tuple(name.lower().removesuffix(".exe") for name in heavy if name)
        self._clock = clock
        self._processes = processes
        self._details = details
        self._gpu = gpu or _GpuReader()
        self._ollama = ollama
        self._known: dict[tuple[int, float], tuple[str, list[str]]] = {}
        self._cpu: dict[tuple[int, float], float] = {}
        self._own: dict[tuple[int, float], str | None] = {}
        self._read_at: float | None = None
        self._polled_at = 0.0  # when the last complete poll ended
        self._state, self._reason = "unknown", "Still looking"
        self._busy_since: float | None = None
        self._busy_at = 0.0
        self._quiet_since: float | None = None
        self._unrecognised: set[str] = set()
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

    def reason(self) -> str:
        return self._reason

    def _run(self) -> None:
        while not self._stop.is_set():
            self.poll()
            self._stop.wait(POLL_SECONDS)

    def poll(self) -> None:
        """Look once and move the state on."""
        unread: list[str] = []
        work = None
        try:
            work = self._look(unread)
        except Exception as exc:  # whatever fails, the answer is "unknown", never "free"
            log.debug("look failed: %s", type(exc).__name__)
            unread.append("programs")
        else:
            if work == "first":
                return
        self._polled_at = self._clock()
        self._settle(work, unread)

    def _settle(self, work: str | None, unread: list[str]) -> None:
        now = self._clock()
        state, reason = self._state, self._reason
        if work:
            self._quiet_since = None
            if self._busy_since is None:
                self._busy_since = now
            self._busy_at = now
            if state == "busy" or now - self._busy_since >= BUSY_AFTER:
                state, reason = "busy", work
        else:
            self._busy_since = None
            held = state == "busy" and now - self._busy_at < FREE_AFTER
            if unread:
                self._quiet_since = None
                if not held:
                    state, reason = "unknown", f"Cannot read {unread[0]}"
            else:
                if self._quiet_since is None:
                    self._quiet_since = now
                if not held and now - self._quiet_since >= FREE_AFTER:
                    state, reason = "free", "Nothing heavy is running"
        changed = state != self._state
        self._state, self._reason = state, reason
        if changed:
            log.info("%s: %s", state, reason)
            if self.on_change:
                try:
                    self.on_change()
                except Exception as exc:
                    log.warning("callback failed: %s", type(exc).__name__)

    def _family(self, proc: Proc) -> str | None:
        """Which heavy program this is, by itself rather than by its parents."""
        key = (proc.pid, proc.created)
        if key not in self._own:
            self._own[key] = self._match(proc)
        return self._own[key]

    def _match(self, proc: Proc) -> str | None:
        _, command = self._known.get((proc.pid, proc.created), ("", []))
        name = proc.name.lower().removesuffix(".exe")
        scripts = {os.path.basename(part).lower().removesuffix(".py") for part in command[1:4]}
        for heavy in self._heavy:
            if name == heavy or heavy in scripts:
                return heavy
        return LOCAL_AI if name.startswith(("ollama", "llama-server")) else None

    def _look(self, unread: list[str]) -> str | None:
        """What heavy work is running now, as a reason."""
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
                    # Only Python is looked at closer: no handle is ever opened on a game.
                    python = p.name.lower().startswith("python")
                    known[key] = self._details(p.pid) if python else ("", [])
                except (psutil.Error, OSError):  # gone since the list was made
                    continue
            cpu[key] = p.cpu
            if elapsed > 0:  # a process new since the last read has all its time in between
                cores[p.pid] = max(0.0, p.cpu - self._cpu.get(key, p.cpu)) / elapsed
        first = self._read_at is None
        self._known, self._cpu, self._read_at = known, cpu, now
        self._own = {key: own for key, own in self._own.items() if key in known}
        try:
            gpu = self._gpu()
        except Exception as exc:
            log.debug("GPU not readable: %s", type(exc).__name__)
            gpu = {}
            unread.append("GPU use")

        families: dict[int, str | None] = {}

        def family(p: Proc) -> str | None:
            if p.pid not in families:
                families[p.pid] = None  # stops a loop of reused ids
                parent = procs.get(p.ppid)
                own = self._family(p)
                if own is None and parent and parent.created <= p.created:
                    own = family(parent)
                families[p.pid] = own
            return families[p.pid]

        load: dict[str, float] = {}
        on_gpu: set[str] = set()
        ai = False
        for p in procs.values():
            owner = family(p)
            sm, enc = gpu.get(p.pid, (0, 0))
            used = cores.get(p.pid, 0.0)
            if owner:
                load[owner] = load.get(owner, 0.0) + used
                if sm >= GPU_PERCENT or enc >= ENCODER_PERCENT:
                    on_gpu.add(owner)
            elif p.name.lower().startswith("python") and sm >= GPU_PERCENT:
                ai = True
            elif (sm >= 40 or used >= 2) and p.name not in self._unrecognised:
                self._unrecognised.add(p.name)
                log.info("unrecognised heavy program: %s", p.name)

        work = None
        for name in self._heavy:
            if name in on_gpu or load.get(name, 0.0) >= CORES:
                work = work or f"{name} is working"
        if LOCAL_AI in on_gpu:
            work = work or "Local AI is running"
        if ai:
            work = work or "A local AI job is using the GPU"
        if any(p.name.lower().startswith("ollama") for p in procs.values()):
            try:
                if any(m.get("size_vram", 0) >= MODEL_BYTES for m in self._ollama()):
                    work = work or "A local AI model is loaded"
            except Exception as exc:
                log.debug("Ollama not readable: %s", type(exc).__name__)
                unread.append("Ollama")
        return "first" if first and not work else work
