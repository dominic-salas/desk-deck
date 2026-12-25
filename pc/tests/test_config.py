import tomllib
from pathlib import Path

import pytest

from config import ConfigError, Limits, load, parse

ROOT = Path(__file__).resolve().parents[2]


def test_no_file_and_an_empty_one_are_fine(tmp_path: Path) -> None:
    path = tmp_path / "config.toml"
    assert load(path).sources == ()
    path.write_text("")
    assert load(path).port == 8765


def test_a_whole_file_even_with_a_mark_in_front(tmp_path: Path) -> None:
    path = tmp_path / "config.toml"
    path.write_text(
        """
[ai]
port = 9000
settle_seconds = 5
unsure_after_minutes = 0
[[ai.source]]
id = "ollama"
name = "Local model"
icon = "model"
server = "http://127.0.0.1:11434"
listen = 11435
[pc]
disks = ["c:", "D"]
heavy_programs = ["blender.exe"]
[game]
graphics_percent = 30
game_graphics_gb = 10.5
[board]
flip = true
song = false
hotkey = "Ctrl + Shift+m"
""",
        encoding="utf-8-sig",
    )
    config = load(path)
    (source,) = config.sources
    assert (config.port, config.settle, config.flip) == (9000, 5.0, True)
    assert (config.unsure_after, config.song) == (0.0, False)
    assert (source.name, source.listen) == ("Local model", 11435)
    assert config.limits == Limits(graphics_percent=30.0, game_graphics_gb=10.5)
    assert config.hotkey == (0x11, 0x10, 0x4D)
    assert config.disks == ("C", "D") and config.heavy == ("blender.exe",)


@pytest.mark.parametrize(
    ("text", "words"),
    [
        ("[ai]\nprot = 1", "has no setting 'prot'"),
        ("[ai]\nport = 80", "1024 to 65535"),
        ("[game]\ngraphics_percent = 0", "above 0, up to 100"),
        ("[game]\ngraphics_percent = nan", "above 0, up to 100"),
        ("[game]\nfps = 60", "has no setting 'fps'"),
        ("[board]\nhotkey = 'ctrl+'", "a shortcut such as"),
        ("[board]\nhotkey = 'shift'", "a shortcut such as"),
        ("[board]\nhotkey = 'x+ctrl'", "a shortcut such as"),
        ("[board]\nhotkey = 'ctrl+ctrl+x'", "a shortcut such as"),
        ("[ai]\nunsure_after_minutes = -1", "from 0 to 10000"),
        ("[board]\nsong = 1", "true or false"),
        ("[board]\nhotkey = 7", "a shortcut such as"),
        ("[ai]\nport = true", "1024 to 65535"),
        ("[ai.source]\nid = 'a'", "[[ai.source]]"),
        ("[[ai.source]]\nname = 'x'", "needs an id"),
        ("[[ai.source]]\nid = 'a b'", "needs an id"),
        ("[[ai.source]]\nid = 'a'\n[[ai.source]]\nid = 'a'", "same id"),
        ("[[ai.source]]\nid = 'a'\nurl = 'file:///c:/x.exe'", "http://"),
        ("[[ai.source]]\nid = 'a'\nserver = 'http://127.0.0.1:1234'", "go together"),
        (
            "[[ai.source]]\nid = 'a'\nserver = 'http://localhost:1234/v1'\nlisten = 1235",
            "without a path",
        ),
        ("[[ai.source]]\nid = 'a'\nserver = 'http://localhost:1234'\nlisten = 1234", "differ"),
        ("[[ai.source]]\nid = 'a'\nserver = 'http://localhost:1'\nlisten = 8765", "same port"),
        ("[pc]\ndisks = 'C'", "list"),
        ("[pc]\ndisks = ['C:/x']", "disks"),
        ("[board]\nflip = 1", "true or false"),
        ("".join(f"[[ai.source]]\nid = 'a{n}'\n" for n in range(17)), "room for 16"),
    ],
)
def test_mistakes_are_explained(text: str, words: str) -> None:
    with pytest.raises(ConfigError) as error:
        parse(tomllib.loads(text))
    assert words in str(error.value)


def test_a_broken_file_is_explained(tmp_path: Path) -> None:
    path = tmp_path / "config.toml"
    path.write_text("[ai")
    with pytest.raises(ConfigError, match="cannot be read"):
        load(path)


def test_the_example_is_valid_as_it_is_and_with_its_parts_switched_on(tmp_path: Path) -> None:
    text = (ROOT / "config.example.toml").read_text(encoding="utf-8")
    assert parse(tomllib.loads(text)).sources
    lines = [line[1:] if line.startswith("#") and line[1:2] != " " else line
             for line in text.splitlines()]  # fmt: skip
    assert len(parse(tomllib.loads("\n".join(lines))).sources) > len(
        parse(tomllib.loads(text)).sources
    )


def test_the_shortcut_button_can_be_changed_or_switched_off() -> None:
    assert parse({}).hotkey == (0x5B, 0x44)
    assert parse({"board": {"hotkey": ""}}).hotkey == ()
    assert parse({"board": {"hotkey": "f13"}}).hotkey == (0x7C,)
