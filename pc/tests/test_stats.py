import struct

import stats

GLOBAL = 0xFFFFFFFF


def entry(value: float, gpu: int, src: int) -> bytes:
    data = bytearray(1324)
    struct.pack_into("<fff", data, 1300, value, 0.0, 100.0)
    struct.pack_into("<III", data, 1312, 0, gpu, src)
    return bytes(data)


def block(stamp: int, *entries: bytes, signature: int = 0x4D41484D) -> bytes:
    header = struct.pack("<IIIIIiII", signature, 0x20000, 32, len(entries), 1324, stamp, 0, 0)
    return header + b"".join(entries)


class Clock:
    def __init__(self, now: float = 0.0) -> None:
        self.now = now

    def __call__(self) -> float:
        return self.now


def temperature(blocks: list[bytes], mono: Clock, wall: Clock) -> stats.MahmTemperature:
    return stats.MahmTemperature(lambda: blocks[0], mono, wall)


def test_reads_cpu_temperature_and_not_the_gpu_one() -> None:
    data = [block(1000, entry(40, 0, 0x80), entry(61, GLOBAL, 0x80))]
    assert temperature(data, Clock(), Clock(1001))() == 61


def test_missing_entry_or_bad_data_is_none() -> None:
    for data in (
        block(1000, entry(40, 0, 0x80)),
        block(1000, entry(3.4e38, GLOBAL, 0x80)),
    ):
        assert temperature([data], Clock(), Clock(1000))() is None
    for data in (
        block(1000, entry(60, GLOBAL, 0x80), signature=0xDEAD),
        b"short",
        block(1000, entry(60, GLOBAL, 0x80))[:100],
    ):
        reader = stats.StatsReader(
            cpu=lambda: 0,
            temp=temperature([data], Clock(), Clock(1000)),
            ram=lambda: 0,
            gpu=lambda: 0,
        )
        assert reader.read().temp is None


def test_old_header_on_first_read_is_stale() -> None:
    data = [block(1000, entry(60, GLOBAL, 0x80))]
    assert temperature(data, Clock(), Clock(1010))() is None


def test_goes_stale_when_header_time_stops_and_recovers() -> None:
    data = [block(1000, entry(60, GLOBAL, 0x80))]
    mono = Clock()
    source = temperature(data, mono, Clock(1000))
    assert source() == 60
    mono.now = 4.9
    assert source() == 60
    mono.now = 5.1
    assert source() is None
    data[0] = block(1006, entry(62, GLOBAL, 0x80))
    assert source() == 62


def test_reader_rounds_and_isolates_failures() -> None:
    def boom() -> float:
        raise OSError("gone")

    reader = stats.StatsReader(
        cpu=lambda: 23.4, temp=boom, ram=lambda: 57.6, gpu=lambda: float("nan")
    )
    assert reader.read() == stats.Stats(cpu=23, temp=None, ram=58, gpu=None)
    assert reader.read() == stats.Stats(cpu=23, temp=None, ram=58, gpu=None)


class FakeNvml:
    def __init__(self) -> None:
        self.inits = 0
        self.broken = True

    def nvmlInit(self) -> None:
        self.inits += 1

    def nvmlDeviceGetHandleByIndex(self, index: int) -> int:
        return index

    def nvmlDeviceGetUtilizationRates(self, handle: int) -> object:
        if self.broken:
            raise RuntimeError("driver reset")
        return type("U", (), {"gpu": 41})()


def test_gpu_load_reinitialises_after_an_error() -> None:
    nvml = FakeNvml()
    reader = stats.StatsReader(
        cpu=lambda: 0, temp=lambda: 0, ram=lambda: 0, gpu=stats.NvmlLoad(nvml)
    )
    assert reader.read().gpu is None
    nvml.broken = False
    assert reader.read().gpu == 41
    assert nvml.inits == 2
