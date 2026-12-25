import logging

import pytest

import game_ready
from game_ready import GameReady, Proc


class World:
    def __init__(self) -> None:
        self.now = 1000.0
        self.procs: dict[int, list[object]] = {}  # pid: [ppid, name, exe, cmd, cores, cpu]
        self.gpu_use: dict[int, tuple[int, int]] = {}
        self.models: list[dict[str, object]] = []
        self.fail: set[str] = set()
        self.gone: set[int] = set()
        self.changes: list[str] = []
        self.feed = GameReady(
            heavy=["blender.exe", "upscale"],
            clock=lambda: self.now,
            processes=self.processes,
            details=self.details,
            gpu=lambda: self.get("gpu", dict(self.gpu_use)),
            ollama=lambda: self.get("ollama", list(self.models)),
        )
        self.feed.on_change = lambda: self.changes.append(self.feed.state())
        self.add(1, 0, "explorer.exe", "C:\\Windows\\explorer.exe")

    def get(self, name, value):
        if name in self.fail:
            raise OSError(name)
        return value

    def add(self, pid, ppid, name, exe, cmd=(), cores=0.0):
        self.procs[pid] = [ppid, name, exe, list(cmd), cores, 0.0]

    def processes(self) -> list[Proc]:
        return self.get(
            "processes",
            [Proc(pid, p[0], 1.0 + pid / 1e6, p[1], p[5]) for pid, p in self.procs.items()],
        )

    def details(self, pid):
        if pid in self.gone:
            raise ProcessLookupError(pid)
        return self.procs[pid][2], self.procs[pid][3]

    def run(self, seconds: float) -> str:
        for _ in range(int(seconds / 5)):
            self.now += 5
            for proc in self.procs.values():
                proc[5] += proc[4] * 5
            self.feed.poll()
        return self.feed.state()

    def game(self):
        self.add(50, 1, "Game.exe", "D:\\steam\\Game.exe", cores=4.0)
        self.gpu_use[50] = (99, 0)

    def render_job(self, cores=3.0):
        self.add(10, 1, "Blender.exe", "C:\\Blender\\blender.exe")
        self.add(11, 10, "ffmpeg.exe", "C:\\tools\\ffmpeg.exe", cores=cores)

    def script(self, cores=0.02):
        self.add(20, 1, "cmd.exe", "C:\\Windows\\cmd.exe")
        command = ["python.exe", "C:\\work\\upscale.py", "in.mp4"]
        self.add(21, 20, "python.exe", "C:\\py\\python.exe", command, cores)

    def ollama_app(self):
        self.add(30, 1, "ollama.exe", "D:\\Ollama\\ollama.exe")


@pytest.fixture
def world() -> World:
    return World()


def test_starts_unknown_and_is_free_after_a_quiet_minute(world):
    assert world.feed.state() == "unknown"
    assert world.run(55) == "unknown"
    assert world.run(15) == "free"
    assert world.feed.reason() == "Nothing heavy is running"


def test_a_game_at_full_load_is_free(world, caplog):
    world.game()
    with caplog.at_level(logging.INFO, "game_ready"):
        assert world.run(120) == "free"
    assert [r.getMessage() for r in caplog.records].count(
        "unrecognised heavy program: Game.exe"
    ) == 1


def test_render_job_is_busy_only_after_ten_seconds(world):
    world.run(70)
    world.render_job()
    assert world.run(10) == "free"
    assert world.run(10) == "busy"
    assert world.feed.reason() == "blender is working"


def test_an_idle_heavy_program_is_free(world):
    world.render_job(cores=0.05)
    assert world.run(120) == "free"


def test_a_named_script_is_free_until_what_it_starts_works_hard(world):
    world.script()
    assert world.run(90) == "free"
    world.add(22, 21, "ffmpeg.exe", "C:\\tools\\ffmpeg.exe", cores=6.0)
    assert world.run(20) == "busy"
    assert world.feed.reason() == "upscale is working"


def test_gpu_encoding_is_busy(world):
    world.script()
    world.gpu_use[21] = (4, 30)
    assert world.run(20) == "busy"


@pytest.mark.parametrize("vram, state", [(8_000_000_000, "busy"), (0, "free")])
def test_ollama_model_holding_gpu_memory_is_busy_even_when_idle(world, vram, state):
    world.ollama_app()
    world.models = [{"size_vram": vram}]
    assert world.run(90) == state


def test_ollama_is_not_asked_when_it_is_not_running(world):
    world.fail = {"ollama"}
    assert world.run(90) == "free"


def test_python_on_the_gpu_is_busy(world):
    world.add(60, 1, "python.exe", "C:\\py\\python.exe", ["python.exe", "train.py"])
    world.gpu_use[60] = (80, 0)
    assert world.run(20) == "busy"
    assert world.feed.reason() == "A local AI job is using the GPU"


def test_short_pause_does_not_flicker(world):
    world.render_job()
    assert world.run(20) == "busy"
    world.procs[11][4] = 0.0
    assert world.run(50) == "busy"
    world.procs[11][4] = 3.0
    world.run(10)
    world.procs[11][4] = 0.0
    assert world.run(55) == "busy"
    assert world.run(10) == "free"
    assert world.changes == ["busy", "free"]


def test_a_burst_shorter_than_ten_seconds_stays_free(world):
    world.run(70)
    world.render_job()
    world.run(10)
    world.procs[11][4] = 0.0
    assert world.run(30) == "free"


@pytest.mark.parametrize("source", ["processes", "gpu", "ollama"])
def test_unreadable_source_is_unknown_never_free(world, source):
    world.ollama_app()
    world.run(70)
    world.fail = {source}
    assert world.run(10) == "unknown"
    assert world.run(120) == "unknown"
    world.fail = set()
    assert world.run(30) == "unknown"
    assert world.run(40) == "free"


def test_work_seen_beats_an_unreadable_source(world):
    world.fail = {"gpu"}
    world.render_job()
    assert world.run(30) == "busy"


def test_process_vanishing_mid_read_is_ignored(world):
    world.render_job()
    world.add(70, 1, "python.exe", "x", cores=1.0)
    world.gone = {70}
    assert world.run(30) == "busy"


def test_only_python_is_looked_at_closer(world):
    world.game()
    world.script()
    world.render_job()
    asked = []
    details = world.feed._details
    world.feed._details = lambda pid: asked.append(world.procs[pid][1]) or details(pid)
    world.run(30)
    assert asked and all(name.startswith("python") for name in asked)


def test_reused_parent_id_is_not_a_parent(world):
    world.render_job(cores=0.0)
    world.add(2, 10, "Game.exe", "D:\\steam\\Game.exe", cores=8.0)  # older than its "parent"
    assert world.run(90) == "free"


def test_bad_callback_does_not_raise(world):
    def boom() -> None:
        raise RuntimeError

    world.feed.on_change = boom
    assert world.run(90) == "free"


def test_real_process_list_includes_this_one():
    import os

    mine = {p.pid: p for p in game_ready.snapshot()}[os.getpid()]
    assert mine.name.lower().startswith("python") and mine.cpu > 0 and mine.ppid > 0


def test_start_and_stop(world):
    world.feed.start()
    world.feed.stop()


def test_a_poll_that_never_returns_stops_reading_as_free(world):
    assert world.run(70) == "free"
    world.now += 30
    assert world.feed.state() == "free"
    world.now += 1
    assert world.feed.state() == "unknown"
    assert world.run(5) == "free"  # a poll that completes is believed again
