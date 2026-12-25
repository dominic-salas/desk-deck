from pathlib import Path

from flags import Flags


def test_a_clear_holds_for_the_same_thing_over_a_restart(tmp_path: Path) -> None:
    path = tmp_path / "deep" / "cleared.json"
    flags = Flags(path)
    assert not flags.cleared("Backup", "monday")
    flags.clear("Backup", "monday")
    again = Flags(path)
    assert again.cleared("Backup", "monday")
    assert not again.cleared("Backup", "tuesday")
    again.over("Backup")
    assert not Flags(path).cleared("Backup", "monday")


def test_a_damaged_file_only_forgets(tmp_path: Path) -> None:
    path = tmp_path / "cleared.json"
    for damage in ("{", "[1]", '{"a": 1}'):
        path.write_text(damage)
        flags = Flags(path)
        assert not flags.cleared("a", "1")
        flags.clear("a", "x")
        assert Flags(path).cleared("a", "x")


def test_the_oldest_are_dropped(tmp_path: Path) -> None:
    flags = Flags(tmp_path / "cleared.json")
    for n in range(70):
        flags.clear(str(n), "x")
    assert not flags.cleared("0", "x") and flags.cleared("69", "x")
