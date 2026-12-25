"""Rows for the More page, all read on this PC. To add one, add a function to _rows()."""

import logging
import shutil
import threading
import time
from collections.abc import Callable, Sequence
from typing import Any

import psutil

from actions import shell_execute
from ollama import ollama_models
from provider import StubInfo
from stats import Gpu, read_gpus

log = logging.getLogger("deskdeck.info")

Row = tuple[str, str, int, str, str]  # label, value, 1 if worth a look, icon, why it is

_EVERY = 15.0
_GB = 1024**3
_LOW, _FINE = 20 * _GB, 25 * _GB  # free space; a small drive is low at a tenth instead


def fixed_disks() -> list[str]:
    return [p.device[0] for p in psutil.disk_partitions() if "fixed" in p.opts and p.fstype]


class PcInfo(StubInfo):
    def __init__(
        self,
        disks: Sequence[str] = (),
        usage: Callable[[str], Any] = shutil.disk_usage,
        find_disks: Callable[[], list[str]] = fixed_disks,
        boot: Callable[[], float] = psutil.boot_time,
        ollama: Callable[[], list[dict[str, Any]]] = ollama_models,
        clock: Callable[[], float] = time.time,
        gpus: Callable[[], list[Gpu]] = read_gpus,
        show: Callable[[str], object] = shell_execute,
    ) -> None:
        super().__init__()
        self._disks = tuple(disks)
        self._usage = usage
        self._find_disks = find_disks
        self._boot = boot
        self._ollama = ollama
        self._clock = clock
        self._gpus = gpus
        self._show = show
        self._shown: list[Row] = []
        self._low: dict[str, bool] = {}
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None

    def start(self) -> None:
        self._stop.clear()
        self._thread = threading.Thread(target=self._run, name="pc-info", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        if self._thread:
            self._thread.join(3)
            self._thread = None

    def rows(self) -> Sequence[Row]:
        return self._shown

    def opens(self, label: str) -> bool:
        return bool(_target(label))

    def open_row(self, label: str) -> None:
        if target := _target(label):
            self._show(target)

    def _run(self) -> None:
        while not self._stop.is_set():
            self.poll()
            self._stop.wait(_EVERY)

    def poll(self) -> None:
        rows = self._rows()
        if rows != self._shown:
            self._shown = rows
            if self.on_change:
                self.on_change()

    def _rows(self) -> list[Row]:
        rows: list[Row] = []
        for source in (self._gpu_rows, self._model_row, self._disk_rows, self._uptime_row):
            try:
                rows += source()
            except Exception as error:  # one that fails leaves the others standing
                log.debug("%s: %s", source.__name__, type(error).__name__)
        return rows

    def _gpu_rows(self) -> list[Row]:
        rows: list[Row] = []
        gpus = self._gpus()
        for number, gpu in enumerate(gpus, 1):
            name = f"GPU {number}" if len(gpus) > 1 else "GPU"
            memory = f"{gpu.used / _GB:.1f} of {gpu.total / _GB:.0f} GB"
            rows.append((f"{name} memory", memory, 0, "gpu", ""))
            rows.append((f"{name} temperature", f"{gpu.temp}\u00b0", 0, "temp", ""))
        return rows

    def _disk_rows(self) -> list[Row]:
        rows: list[Row] = []
        for disk in self._disks or self._find_disks():
            try:
                usage = self._usage(f"{disk}:\\")
            except OSError:  # such as a USB drive that is out
                continue
            was = self._low.get(disk)
            low = usage.free < min(_FINE if was else _LOW, usage.total / (8 if was else 10))
            self._low[disk] = low
            if low and was is False and self.on_note:  # not again at every sign-in
                self.on_note("Disk nearly full", f"{disk}: has {_size(usage.free)} left", False)
            value = f"{_size(usage.free)} of {_size(usage.total)}"
            rows.append((f"{disk}: free", value, int(low), "disk", "low"))
        return rows

    def _uptime_row(self) -> list[Row]:
        hours = int((self._clock() - self._boot()) // 3600)
        value = f"{hours // 24} days" if hours >= 48 else f"{hours} h"
        return [("PC on for", value, 0, "clock", "")]

    def _model_row(self) -> list[Row]:
        # How many and not which: a model's name can say what it is used for.
        return [("Models loaded", str(len(self._ollama())), 0, "model", "")]


def _target(label: str) -> str:
    """What a tap on a row opens: the drive itself, or Task Manager for a graphics card."""
    if label.endswith(": free"):
        return f"{label[0]}:\\"
    return "taskmgr.exe" if label.startswith("GPU") else ""


def _size(count: float) -> str:
    gigabytes = count / _GB
    return f"{gigabytes / 1024:.1f} TB" if gigabytes >= 1000 else f"{gigabytes:.0f} GB"
