import ctypes

import actions


class Fakes:
    def __init__(
        self,
        accept: int | None = None,
        shell_ok: bool = True,
        player: bool | None = None,
        admin: bool = False,
        gaming: bool = False,
    ) -> None:
        self.player, self.admin, self.gaming = player, admin, gaming
        self.controlled: list[str] = []
        self.sent: list[list[tuple[int, bool]]] = []
        self.opened: list[str] = []
        self.darkened = 0
        self.accept = accept
        self.shell_ok = shell_ok
        self.hotkey: tuple[int, ...] = ()

    def send_input(self, events: list[tuple[int, bool]]) -> int:
        self.sent.append(events)
        return len(events) if self.accept is None else self.accept

    def shell_execute(self, program: str) -> bool:
        self.opened.append(program)
        return self.shell_ok

    def screens_off(self) -> bool:
        self.darkened += 1
        return True

    def actions(self) -> actions.Actions:
        return actions.Actions(
            self.hotkey,
            self.send_input,
            self.shell_execute,
            self.screens_off,
            self.control,
            lambda: self.gaming,
            lambda: not self.admin,
        )

    def control(self, key: str) -> bool | None:
        self.controlled.append(key)
        return self.player


def chord(*keys: int) -> list[tuple[int, bool]]:
    return [(k, False) for k in keys] + [(k, True) for k in reversed(keys)]


def test_task_sends_ctrl_shift_esc() -> None:
    fakes = Fakes()
    assert fakes.actions().perform("task")
    assert fakes.sent == [chord(0x11, 0x10, 0x1B)]
    assert fakes.opened == []


def test_task_falls_back_to_taskmgr_and_releases_keys() -> None:
    fakes = Fakes(accept=2)
    assert fakes.actions().perform("task")
    assert fakes.sent[1] == [(0x1B, True), (0x10, True), (0x11, True)]
    assert fakes.opened == ["taskmgr.exe"]


def test_media_goes_to_the_player_and_says_whether_it_took_it() -> None:
    for took in (True, False):
        fakes = Fakes(player=took)
        assert [fakes.actions().perform(k) for k in ("play", "back", "skip")] == [took] * 3
        assert fakes.controlled == ["play", "back", "skip"]
        assert fakes.sent == []


def test_without_a_player_the_media_key_is_tried_but_not_called_a_success() -> None:
    fakes = Fakes()
    deck = fakes.actions()
    assert not any([deck.perform("play"), deck.perform("back"), deck.perform("skip")])
    assert fakes.sent == [chord(0xB3), chord(0xB1), chord(0xB0)]


def test_snip_and_screens() -> None:
    fakes = Fakes()
    assert fakes.actions().perform("snip") and fakes.actions().perform("screens")
    assert fakes.sent == [chord(0x5B, 0x10, 0x53)]
    assert fakes.darkened == 1


def test_the_shortcut_button_sends_what_the_settings_say() -> None:
    fakes = Fakes()
    assert not fakes.actions().perform("hotkey")
    fakes.hotkey = (0x11, 0x10, 0x4D)
    assert fakes.actions().perform("hotkey")
    assert fakes.sent == [chord(0x11, 0x10, 0x4D)]


def test_an_administrators_window_in_front_gets_no_keys() -> None:
    fakes = Fakes(admin=True)
    fakes.hotkey = (0x5B, 0x44)
    assert fakes.actions().perform("task") and fakes.actions().perform("snip")
    assert not fakes.actions().perform("hotkey")
    assert fakes.sent == []
    assert fakes.opened == ["taskmgr.exe", "ms-screenclip:"]


def test_a_game_in_front_is_never_asked_what_it_is() -> None:
    fakes = Fakes(admin=True, gaming=True)
    assert fakes.actions().perform("snip")
    assert fakes.opened == []


def test_unknown_key_does_nothing_and_blocked_input_reports_failure() -> None:
    fakes = Fakes(accept=0)
    deck = fakes.actions()
    assert not deck.perform("reboot")
    assert not deck.perform("lock")
    assert not deck.perform("play")
    assert fakes.opened == []


def test_input_structure_matches_windows() -> None:
    assert ctypes.sizeof(actions.Input) == (40 if ctypes.sizeof(ctypes.c_void_p) == 8 else 28)
    built = actions.build_inputs([(0x5B, False), (0x53, True)])
    assert [(i.type, i.u.ki.wVk, i.u.ki.dwFlags) for i in built] == [(1, 0x5B, 1), (1, 0x53, 2)]
