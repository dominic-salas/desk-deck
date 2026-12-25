"""CPU, CPU temperature, RAM and GPU load. A source that fails reads as None."""

import ctypes
import math
import struct
import time
from collections.abc import Callable
from ctypes import wintypes
from dataclasses import dataclass
from typing import Any

import psutil
import pynvml

Source = Callable[[], float | None]

_SIGNATURE = 0x4D41484D  # "MAHM"
_HEADER = struct.Struct("<IIIIIi")
_ENTRY_MIN = 1324
_CPU_TEMPERATURE = 0x80
_NOT_A_GPU = 0xFFFFFFFF
_STALE_AFTER = 5.0


@dataclass(frozen=True)
class Stats:
    cpu: int | None
    temp: int | None
    ram: int | None
    gpu: int | None


def read_mahm() -> bytes:
    """Copy MSI Afterburner's shared memory block."""
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenFileMappingW.restype = wintypes.HANDLE
    kernel32.OpenFileMappingW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
    kernel32.MapViewOfFile.restype = ctypes.c_void_p
    kernel32.MapViewOfFile.argtypes = [
        wintypes.HANDLE,
        wintypes.DWORD,
        wintypes.DWORD,
        wintypes.DWORD,
        ctypes.c_size_t,
    ]
    kernel32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    file_map_read = 4
    handle = kernel32.OpenFileMappingW(file_map_read, False, "MAHMSharedMemory")
    if not handle:
        raise OSError("MSI Afterburner shared memory is not available")
    try:
        view = kernel32.MapViewOfFile(handle, file_map_read, 0, 0, 0)
        if not view:
            raise OSError("cannot map MSI Afterburner shared memory")
        try:
            head = ctypes.string_at(view, _HEADER.size)
            signature, _, header_size, count, entry_size, _ = _HEADER.unpack(head)
            if signature != _SIGNATURE or count > 1024 or entry_size > 4096 or header_size > 4096:
                return head
            return ctypes.string_at(view, header_size + count * entry_size)
        finally:
            kernel32.UnmapViewOfFile(view)
    finally:
        kernel32.CloseHandle(handle)


def parse_mahm(data: bytes) -> tuple[int, float | None]:
    """Return (header time, CPU temperature) from a shared memory block."""
    signature, _, header_size, count, entry_size, stamp = _HEADER.unpack_from(data)
    if signature != _SIGNATURE or entry_size < _ENTRY_MIN:
        raise ValueError("not a monitoring block")
    for index in range(count):
        offset = header_size + index * entry_size
        (value,) = struct.unpack_from("<f", data, offset + 1300)
        gpu, source = struct.unpack_from("<II", data, offset + 1316)
        if source == _CPU_TEMPERATURE and gpu == _NOT_A_GPU:
            # Afterburner writes FLT_MAX for a reading it does not have.
            return stamp, value if value < 3e38 else None
    return stamp, None


class MahmTemperature:
    def __init__(
        self,
        read_block: Callable[[], bytes] = read_mahm,
        clock: Callable[[], float] = time.monotonic,
        wall: Callable[[], float] = time.time,
    ) -> None:
        self._read_block = read_block
        self._clock = clock
        self._wall = wall
        self._stamp: int | None = None
        self._changed = 0.0

    def __call__(self) -> float | None:
        stamp, value = parse_mahm(self._read_block())
        now = self._clock()
        if stamp != self._stamp:
            # On the first read nothing has been seen to advance, so judge by age.
            old = self._stamp is None and self._wall() - stamp > _STALE_AFTER
            self._stamp = stamp
            self._changed = now - _STALE_AFTER - 1 if old else now
        return value if now - self._changed <= _STALE_AFTER else None


@dataclass(frozen=True)
class Gpu:
    used: int  # bytes of its memory
    total: int
    temp: int


def read_gpus(nvml: Any = pynvml) -> list[Gpu]:
    """Every NVIDIA GPU. Raises if there is no NVIDIA driver."""
    nvml.nvmlInit()
    try:
        found = []
        for index in range(nvml.nvmlDeviceGetCount()):
            handle = nvml.nvmlDeviceGetHandleByIndex(index)
            memory = nvml.nvmlDeviceGetMemoryInfo(handle)
            temp = nvml.nvmlDeviceGetTemperature(handle, nvml.NVML_TEMPERATURE_GPU)
            found.append(Gpu(int(memory.used), int(memory.total), int(temp)))
        return found
    finally:
        nvml.nvmlShutdown()


class NvmlLoad:
    def __init__(self, nvml: Any = pynvml) -> None:
        self._nvml = nvml
        self._handle: Any = None

    def __call__(self) -> float:
        try:
            if self._handle is None:
                self._nvml.nvmlInit()
                self._handle = self._nvml.nvmlDeviceGetHandleByIndex(0)
            return float(self._nvml.nvmlDeviceGetUtilizationRates(self._handle).gpu)
        except Exception:
            self._handle = None
            raise


def _cpu_percent() -> float:
    return float(psutil.cpu_percent(None))


def _ram_percent() -> float:
    return float(psutil.virtual_memory().percent)


def _whole(source: Source) -> int | None:
    try:
        value = source()
        return None if value is None or not math.isfinite(value) else round(value)
    except Exception:
        return None


class StatsReader:
    def __init__(
        self,
        cpu: Source = _cpu_percent,
        temp: Source | None = None,
        ram: Source = _ram_percent,
        gpu: Source | None = None,
    ) -> None:
        self._cpu = cpu
        self._temp = temp or MahmTemperature()
        self._ram = ram
        self._gpu = gpu or NvmlLoad()
        # psutil measures CPU since the previous call, so the first one is meaningless.
        _whole(cpu)

    def read(self) -> Stats:
        return Stats(
            cpu=_whole(self._cpu),
            temp=_whole(self._temp),
            ram=_whole(self._ram),
            gpu=_whole(self._gpu),
        )
