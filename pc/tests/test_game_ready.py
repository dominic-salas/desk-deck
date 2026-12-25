import json
from pathlib import Path

import pytest

import game_ready
from config import Limits
from game_ready import CPU, GPU, RAM, VRAM, Card, GameReady, Proc

STEAM = "D:\\SteamLibrary\\steamapps\\common"


class World:
    """A 24 thread PC with a 12.3 GB card, 20 GB of memory left and nothing going on."""

    def __init__(self, tmp: Path) -> None:
        self.now = 1000.0
        self.procs: dict[int, dict] = {}
        self.fail: set[str] = set()
        self.gone: set[int] = set()
        self.asked: list[str] = []
        self.front = 1
        self.left = 20.0
        self.worked = 0.0  # processor time of programs that have ended
        self.unclaimed = 0.0
        self.tmp = tmp
        self.limits = Limits()
        self.changes: list[str] = []
        self.feed = self.make()
        self.add(1, 0, "explorer.exe", "C:\\Windows\\explorer.exe", holds=0.2)
        self.add(2, 0, "dwm.exe", "C:\\Windows\\System32\\dwm.exe", gpu=3, holds=1.1)

    def make(self) -> GameReady:
        feed = GameReady(
            folder=self.tmp,
            heavy=["blender.exe", "upscale"],
            limits=self.limits,
            clock=lambda: self.now,
            processes=self.processes,
            details=self.details,
            card=self,
            left=lambda: self.get("memory", self.left),
            front=lambda: self.front,
            image=lambda pid: self.procs[pid]["exe"] if pid in self.procs else "",
            worked=lambda: self.worked + sum(p["cpu"] for p in self.procs.values()),
            threads=24,
        )
        feed.on_change = lambda: self.changes.append(feed.state())
        return feed

    def get(self, name, value):
        if name in self.fail:
            raise OSError(name)
        return value

    def add(self, pid, ppid, name, exe, cmd=(), cores=0.0, gpu=0.0, holds=0.0, ram=0.1, low=False):
        self.procs[pid] = {
            "ppid": ppid, "name": name, "exe": exe, "cmd": list(cmd), "cores": cores,
            "gpu": gpu, "holds": holds, "ram": ram, "low": low, "cpu": 0.0,
        }  # fmt: skip

    def processes(self) -> list[Proc]:
        listed = [
            Proc(pid, p["ppid"], 1.0 + pid / 1e6, p["name"], p["cpu"], p["ram"], p["low"])
            for pid, p in self.procs.items()
        ]
        return self.get("processes", listed)

    def details(self, pid, name):
        self.asked.append(name)
        if pid in self.gone:
            raise ProcessLookupError(pid)
        return self.procs[pid]["exe"], self.procs[pid]["cmd"]

    def sample(self) -> None:
        pass

    def read(self) -> Card:
        use = {pid: p["gpu"] for pid, p in self.procs.items() if p["gpu"]}
        held = {pid: p["holds"] for pid, p in self.procs.items() if p["holds"]}
        return self.get("card", Card(12.3, use, held, self.unclaimed))

    def run(self, seconds: float) -> str:
        for _ in range(int(seconds / 5)):
            self.now += 5
            for proc in self.procs.values():
                proc["cpu"] += proc["cores"] * 5
            self.feed.poll()
        return self.feed.state()

    def use(self, kind: int) -> int | None:
        return self.feed.report().use[kind]

    def game(self, path=STEAM + "\\MarvelRivals\\Marvel-Win64-Shipping.exe", pid=50):
        name = path.rsplit("\\", 1)[1]
        self.add(pid, 1, name, path, cores=9.0, gpu=88, holds=8.0, ram=9.0)

    def render(self, **use):
        self.add(10, 1, "Blender.exe", "C:\\Blender\\blender.exe")
        self.add(11, 10, "ffmpeg.exe", "C:\\tools\\ffmpeg.exe", **use)

    def upscale(self, **use):
        self.add(20, 1, "upscale.exe", "C:\\work\\upscale.exe")
        self.add(21, 20, "python.exe", "C:\\py\\python.exe", ["python.exe", "x"], **use)

    def noted(self) -> list[dict]:
        text = (self.tmp / "games.jsonl").read_text(encoding="utf-8")
        return [json.loads(line) for line in text.splitlines()]


@pytest.fixture
def world(tmp_path: Path) -> World:
    return World(tmp_path)


def test_knows_a_game_in_front_and_takes_an_unreadable_one_for_a_game(world):
    world.add(20, 1, "deadlock.exe", STEAM + "\\Deadlock\\game\\bin\\deadlock.exe")
    assert not world.feed.game_in_front()  # explorer
    world.front = 20
    assert world.feed.game_in_front()
    world.front = 99
    assert world.feed.game_in_front()


def test_starts_unknown_and_is_free_after_half_a_minute(world):
    assert world.feed.state() == "unknown" and world.feed.report().why == "Still looking"
    assert world.run(30) == "unknown"
    assert world.run(5) == "free"
    assert world.feed.report().why == "Nothing heavy is running."


@pytest.mark.parametrize(
    "path, name",
    [
        (STEAM + "\\MarvelRivals\\MarvelGame\\Marvel-Win64-Shipping.exe", "Marvel Rivals"),
        (STEAM + "\\Deadlock\\game\\bin\\win64\\deadlock.exe", "Deadlock"),
        (STEAM + "\\Call of Duty HQ\\cod.exe", "Call of Duty"),
        ("C:\\Battle.net\\cod26-cod.exe", "Call of Duty"),
        ("D:\\Riot Games\\League of Legends\\Game\\League of Legends.exe", "League of Legends"),
        ("D:\\riot\\Riot Games\\VALORANT\\live\\VALORANT-Win64-Shipping.exe", "Valorant"),
        ("C:\\Program Files\\WindowsApps\\x\\Minecraft.Windows.exe", "Minecraft"),
        ("C:\\Users\\x\\.minecraft\\runtime\\bin\\javaw.exe", "Minecraft"),
        (STEAM + "\\Palworld\\Pal\\Palworld-Win64-Shipping.exe", "Palworld"),
    ],
)  # fmt: skip
def test_a_game_at_full_load_never_makes_it_busy(world, path, name):
    world.game(path)
    assert world.run(200) == "free"
    assert world.feed.report().last == name
    assert world.use(GPU) == 0 and world.use(CPU) == 0


def test_a_game_nobody_listed_counts_as_one_once_it_is_in_front(world):
    world.game("E:\\Itch\\NewGame.exe")
    world.front = 50
    assert world.run(200) == "free"
    world.front = 1  # and stays one when something else comes in front
    assert world.run(200) == "free" and world.feed.report().last == "NewGame"


@pytest.mark.parametrize("name", ["chrome.exe", "blender.exe", "wallpaper64.exe"])
def test_heavy_programs_in_front_are_not_games(world, name):
    world.game(STEAM + "\\wallpaper_engine\\" + name)
    world.front = 50
    assert world.run(60) == "busy"


def test_starts_of_games_are_not_asked_about(world):
    world.game()
    world.run(100)
    assert world.feed.report().last == ""


def test_a_steady_render_is_busy_within_half_a_minute_and_names_itself(world):
    world.run(60)
    world.upscale(gpu=30, holds=1.0)
    assert world.run(10) == "free"
    assert world.run(15) == "busy"
    world.run(20)
    assert world.feed.report().why == "Upscale is using 30% of your graphics card."
    assert world.use(GPU) == 150


def test_light_background_work_is_free(world):
    world.upscale(gpu=8, holds=1.4, cores=2)
    world.render(cores=2)
    world.add(60, 1, "TIDAL.exe", "C:\\TIDAL.exe", gpu=1, holds=0.2)
    assert world.run(120) == "free"
    assert world.feed.report().why == "Upscale and others are using 4 of 24 processor threads."


def test_a_listed_script_is_named_and_any_other_python_is_a_job(world):
    script = ["python.exe", "C:\\work\\upscale.py", "in.mp4"]
    world.add(70, 1, "python.exe", "C:\\py\\python.exe", script, gpu=60)
    world.run(60)
    assert world.feed.report().why == "Upscale is using 60% of your graphics card."
    world.procs[70]["gpu"] = 0
    world.add(71, 1, "python.exe", "C:\\py\\python.exe", ["python.exe", "train.py"], gpu=60)
    world.run(60)
    assert world.feed.report().why == "A Python job is using 60% of your graphics card."


def test_the_limits_come_from_the_settings(world):
    world.limits = Limits(graphics_percent=40, processor_percent=75, game_graphics_gb=4)
    world.feed = world.make()
    world.upscale(gpu=30, cores=12, holds=5.0)
    assert world.run(60) == "free"
    assert (world.use(GPU), world.use(CPU)) == (75, 65)
    world.procs[21]["gpu"] = 45
    assert world.run(60) == "busy"


def test_many_small_loads_add_up(world):
    world.upscale(gpu=9)
    world.render(gpu=8)
    world.add(60, 1, "chrome.exe", "C:\\chrome.exe", gpu=7)
    assert world.run(60) == "busy"
    assert world.feed.report().why == "Upscale and others are using 24% of your graphics card."


def test_short_heavy_bursts_count(world):
    world.upscale()
    for turn in range(24):
        world.procs[21]["gpu"] = 60 if turn % 5 == 0 else 0  # 12% on average
        state = world.run(5)
    assert state == "busy"


def test_one_spike_does_not(world):
    world.run(60)
    world.upscale(gpu=90)
    world.run(5)
    world.procs[21]["gpu"] = 0
    assert world.run(120) == "free" and world.changes.count("busy") == 0


def test_the_processor_counts_by_priority(world):
    world.render(cores=12)
    assert world.run(60) == "busy"
    assert world.feed.report().why == "Blender is using 12 of 24 processor threads."
    world.procs[11]["low"] = True
    assert world.run(200) == "free" and world.use(CPU) == 75


def test_graphics_memory_in_use_leaves_too_little_for_a_game(world):
    world.upscale(gpu=3, holds=5.0)
    assert world.run(60) == "busy"
    assert world.feed.report().why == "Upscale holds 5.0 GB of graphics memory."
    world.procs[21]["gpu"] = 0  # idle: Windows can move it out of the way
    assert world.run(200) == "free"


def test_a_big_idle_model_still_counts(world):
    world.add(30, 1, "ollama.exe", "D:\\Ollama\\ollama.exe", holds=9.0)
    assert world.run(60) == "busy"
    assert world.feed.report().why == "The local AI holds 4.5 GB of graphics memory."


def test_memory_counts_only_when_there_is_little_left(world):
    world.upscale(ram=6.0)
    assert world.run(60) == "free"
    world.left = 6.0
    assert world.run(60) == "busy"
    assert world.feed.report().why == "Upscale holds 6.1 GB of memory."


def test_what_a_running_game_took_is_not_missing(world):
    world.upscale(ram=6.0)
    world.game()
    world.left = 8.0  # 17 before the game came
    assert world.run(60) == "free"


def test_memory_that_is_all_but_full_counts_whoever_holds_it(world):
    world.left = 4.0
    world.add(60, 1, "chrome.exe", "C:\\chrome.exe", ram=9.0)
    assert world.run(60) == "free"
    world.left = 1.5
    assert world.run(60) == "busy"
    assert world.feed.report().why.startswith("So little memory is free")
    world.game()  # it has what it wanted
    assert world.run(120) == "free"


def test_many_short_programs_count_unless_a_game_may_have_started_them(world):
    def build(seconds):
        for _ in range(seconds // 5):
            world.worked += 5 * 14
            world.run(5)
        return world.feed.state()

    world.run(5)
    assert build(60) == "busy"
    assert world.feed.report().why == "A row of short jobs is using 14 of 24 processor threads."
    world.game()
    assert build(150) == "free"


def test_use_that_windows_gives_nobody_counts_unless_a_game_runs(world):
    world.unclaimed = 60.0
    assert world.run(60) == "busy"
    assert world.feed.report().why == "Something is using 60% of your graphics card."
    world.game()
    assert world.run(120) == "free"


def test_it_waits_before_it_is_free_again(world):
    world.upscale(gpu=60)
    world.run(60)
    del world.procs[21]
    assert world.run(100) == "busy"
    assert world.feed.report().why.startswith("It has just calmed down")
    assert world.run(25) == "free"


@pytest.mark.parametrize(
    "source, name", [("card", "graphics card"), ("memory", "memory"), ("processes", "programs")]
)
def test_a_failed_read_is_unknown_never_free(world, source, name):
    world.run(60)
    world.fail = {source}
    assert world.run(5) == "unknown"
    assert world.feed.report().why == f"Can't read the {name}."
    assert world.feed.report().use == (None,) * 4
    world.fail = set()
    assert world.run(25) == "unknown"
    assert world.run(10) == "free"


def test_a_failed_read_keeps_busy_for_a_while_only(world):
    world.upscale(gpu=60)
    world.run(60)
    world.fail = {"card"}
    assert world.run(60) == "busy"
    assert world.run(60) == "unknown"


def test_unknown_when_polling_stops(world):
    world.run(60)
    world.now += 31
    assert world.feed.state() == "unknown"


def test_a_program_that_ends_while_it_is_looked_at_is_skipped(world):
    world.upscale(gpu=60)
    world.gone = {20, 21}
    assert world.run(60) == "busy"  # its load still counts
    assert world.feed.report().why == "Upscale is using 60% of your graphics card."


# ---- verdicts ----


def play(world, minutes=5):
    world.game()
    world.run(minutes * 60)
    del world.procs[50]
    world.run(90)


def test_it_lagged_while_green_makes_the_heaviest_limit_stricter(world):
    world.upscale(gpu=15)
    play(world)
    assert world.feed.state() == "free" and world.feed.report().last == "Marvel Rivals"
    line, undo = world.feed.judge("lag")
    assert undo and line == "It turns yellow sooner now: at 16% of the graphics card, not 20%."
    assert world.feed.report().tuned and world.feed.report().last == ""
    assert world.use(GPU) == 95


def test_a_second_lag_moves_it_past_the_load(world):
    world.upscale(gpu=15)
    for _ in range(2):
        play(world)
        world.feed.judge("lag")
    assert world.run(10) == "busy"


def test_it_ran_fine_while_yellow_allows_more(world):
    world.upscale(gpu=26)
    play(world)
    assert world.feed.state() == "busy"
    line, undo = world.feed.judge("fine")
    assert undo and line == "It turns yellow later now: at 25% of the graphics card, not 20%."
    play(world)
    world.feed.judge("fine")
    assert world.run(120) == "free"


@pytest.mark.parametrize(
    "gpu, verdict, says",
    [
        (15, "fine", "Good, that fits. The limits stay as they are."),
        (30, "lag", "That fits: it was over the limit. Nothing to change."),
        (2, "lag", "Nothing else was using much, so it was the game or the network."),
    ],
)
def test_a_verdict_that_teaches_nothing_changes_nothing(world, gpu, verdict, says):
    world.upscale(gpu=gpu)
    play(world)
    assert world.feed.judge(verdict) == (says, False)
    assert not world.feed.report().tuned


def test_without_a_game_the_verdict_is_about_now(world):
    world.upscale(gpu=15)
    world.run(60)
    assert world.feed.report().last == ""
    assert world.feed.judge("lag")[1]


def test_a_game_long_ago_is_not_asked_about(world):
    play(world)
    assert world.feed.report().last == "Marvel Rivals"
    world.run(3600)
    assert world.feed.report().last == ""


def test_a_verdict_shows_at_once_and_a_second_tap_changes_nothing(world):
    world.upscale(gpu=24)
    assert world.run(60) == "busy"
    assert world.feed.judge("fine")[1]
    assert world.feed.state() == "free" and world.use(GPU) == 95
    assert not world.feed.judge("fine")[1]


def test_undo_gives_back_only_the_game_that_verdict_was_about(world):
    assert world.feed.judge("undo") == ("There is nothing to undo.", False)
    world.upscale(gpu=15)
    play(world)
    world.feed.judge("lag")
    world.feed.judge("reset")
    world.feed.judge("undo")
    assert world.feed.report().last == ""
    world.feed.judge("undo")
    assert world.feed.report().last == "Marvel Rivals"


def test_a_reset_between_the_game_and_the_verdict_does_not_mislead_it(world):
    world.upscale(gpu=15)
    world.run(60)
    world.feed.judge("lag")
    world.feed.judge("lag")
    play(world)  # yellow all the while, by the stricter limit
    world.feed.judge("reset")
    assert world.feed.judge("fine") == ("Good, that fits. The limits stay as they are.", False)


def test_it_names_the_limit_that_moved(world):
    world.feed._factors = [2.5, 1.0, 1.0, 1.0]
    world.upscale(gpu=80, cores=12)
    world.run(60)
    assert "processor threads" in world.feed.judge("fine")[0]


def test_undo_and_reset(world):
    world.upscale(gpu=15)
    play(world)
    world.feed.judge("lag")
    assert world.feed.judge("undo") == ("Undone. The limits are as they were.", False)
    assert not world.feed.report().tuned and world.feed.report().last == "Marvel Rivals"
    world.feed.judge("lag")
    assert world.feed.judge("reset") == ("Back to the normal limits.", True)
    assert not world.feed.report().tuned
    world.feed.judge("undo")
    assert world.feed.report().tuned


def test_limits_move_only_so_far(world):
    world.upscale(gpu=19)
    world.run(60)
    lines = []
    for _ in range(12):
        world.procs[21]["gpu"] *= 0.8
        world.run(150)
        lines.append(world.feed.judge("lag")[0])
    assert "That limit is as far as it goes already." in lines
    assert min(json.loads((world.tmp / "game_limits.json").read_text())["factors"]) == 0.4


def test_the_correction_outlives_a_restart_and_a_broken_file_does_not_stop_it(world):
    world.upscale(gpu=15)
    world.run(60)
    world.feed.judge("lag")
    assert world.make()._factors[GPU] == 0.8
    (world.tmp / "game_limits.json").write_text('{"factors": [1, "x"]}')
    assert world.make()._factors == [1.0] * 4


def test_games_and_verdicts_are_noted_for_later(world):
    world.upscale(gpu=10)
    play(world)
    world.feed.judge("fine")
    game, verdict = world.noted()
    assert (game["kind"], game["game"], game["minutes"]) == ("game", "Marvel Rivals", 5)
    assert 0.45 <= game["use"][GPU] <= 0.5
    assert verdict["kind"] == "fine" and verdict["game"] == "Marvel Rivals"


def test_every_line_fits_the_board(world):
    world.add(60, 1, "A" * 60 + ".exe", "C:\\a.exe", gpu=100, cores=24, holds=11.9, ram=30)
    world.add(61, 1, "B" * 60 + ".exe", "C:\\b.exe", gpu=99, cores=24, holds=11.9, ram=30)
    world.run(60)
    for kind in (GPU, VRAM, CPU, RAM):
        assert len(world.feed._sentence(kind)) <= 80
        for before in (0.4, 2.5):
            assert len(f"It turns yellow sooner now: {world.feed._limit_said(kind, before)}.") <= 80


# ---- reading this PC ----


def test_the_real_process_list_and_paths():
    import os

    procs = {p.pid: p for p in game_ready.snapshot()}
    me = procs[os.getpid()]
    assert me.name.lower().startswith("python") and me.cpu > 0 and 0.005 < me.memory < 5
    assert os.path.exists(game_ready.image_path(me.pid))
    path, command = game_ready.process_details(me.pid, me.name)
    assert path.lower().endswith(".exe") and command


def test_only_python_is_opened(monkeypatch):
    opened = []
    monkeypatch.setattr(game_ready, "image_path", lambda pid: "D:\\x\\game.exe")
    monkeypatch.setattr(game_ready.psutil, "Process", opened.append)
    assert game_ready.process_details(5, "VALORANT-Win64-Shipping.exe") == ("D:\\x\\game.exe", [])
    assert not opened
