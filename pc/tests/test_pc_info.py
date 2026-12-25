from types import SimpleNamespace
from typing import Any

from pc_info import PcInfo
from stats import Gpu

GB = 1024**3


def test_rows_and_one_note_when_a_disk_fills_up() -> None:
    free = {"C": 100 * GB, "D": 2000 * GB}
    notes: list[tuple[str, str, bool]] = []
    changes: list[int] = []

    def usage(path: str) -> SimpleNamespace:
        if path == "E:\\":
            raise OSError
        return SimpleNamespace(free=free[path[0]], total=4000 * GB)

    info = PcInfo(
        (), usage, lambda: ["C", "D", "E"], lambda: 0, lambda: [{}, {}], lambda: 180_000, list
    )
    info.on_note = lambda *note: notes.append(note)
    info.on_change = lambda: changes.append(1)
    info.poll()
    info.poll()
    assert list(info.rows()) == [
        ("Models loaded", "2", 0, "model", ""),
        ("C: free", "100 GB of 3.9 TB", 0, "disk", "low"),
        ("D: free", "2.0 TB of 3.9 TB", 0, "disk", "low"),
        ("PC on for", "2 days", 0, "clock", ""),
    ]
    assert len(changes) == 1
    for left in (19, 22, 19, 30, 19):
        free["C"] = left * GB
        info.poll()
    assert notes == [("Disk nearly full", "C: has 19 GB left", False)] * 2
    assert info.rows()[1][2] == 1


def test_a_disk_already_low_at_the_start_is_shown_without_a_note() -> None:
    notes: list[object] = []

    def gone() -> list[Any]:
        raise OSError

    full = SimpleNamespace(free=GB, total=100 * GB)
    info = PcInfo(("C",), lambda path: full, ollama=gone, gpus=gone)
    info.on_note = lambda *note: notes.append(note)
    info.poll()
    assert info.rows()[0][2] == 1 and len(info.rows()) == 2 and not notes


def test_each_gpu_has_its_own_rows_and_none_is_no_trouble() -> None:
    def rows(*gpus: Gpu) -> list[tuple[str, str]]:
        info = PcInfo((), lambda path: None, list, ollama=list, gpus=lambda: list(gpus))
        info.poll()
        return [(label, value) for label, value, *_ in info.rows() if label.startswith("GPU")]

    assert rows() == []
    first, second = Gpu(int(9.2 * GB), 24 * GB, 61), Gpu(0, 12 * GB, 38)
    assert rows(first) == [("GPU memory", "9.2 of 24 GB"), ("GPU temperature", "61\u00b0")]
    assert [label for label, _ in rows(first, second)] == [
        "GPU 1 memory",
        "GPU 1 temperature",
        "GPU 2 memory",
        "GPU 2 temperature",
    ]


def test_a_tap_opens_the_drive_or_task_manager() -> None:
    shown: list[str] = []
    info = PcInfo(show=shown.append)
    for label in ("D: free", "GPU 2 memory", "PC on for", "Models loaded"):
        assert info.opens(label) is (label[0] in "DG")
        info.open_row(label)
    assert shown == ["D:\\", "taskmgr.exe"]


def test_the_real_sources_answer() -> None:
    info = PcInfo(ollama=list)
    info.poll()
    assert any(label.endswith("free") for label, *_ in info.rows())
