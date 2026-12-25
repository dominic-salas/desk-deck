"""The PC side of the board's action buttons."""

import ctypes
from collections.abc import Callable, Sequence
from ctypes import wintypes

Keys = list[tuple[int, bool]]  # (virtual key, is release)

_CTRL, _SHIFT, _ESC, _S, _LWIN = 0x11, 0x10, 0x1B, 0x53, 0x5B
_NEXT_TRACK, _PREVIOUS_TRACK, _PLAY_PAUSE = 0xB0, 0xB1, 0xB3
# Insert, Delete, Home, End, Page Up and Down and the arrows are the keypad's without the mark.
_EDITING = {*range(0x21, 0x29), 0x2D, 0x2E}
_EXTENDED_KEYS = {_LWIN, _NEXT_TRACK, _PREVIOUS_TRACK, _PLAY_PAUSE, *_EDITING}
_KEYBOARD, _EXTENDED, _KEYUP = 1, 0x1, 0x2
_BROADCAST, _SYSCOMMAND, _MONITOR_POWER, _OFF = 0xFFFF, 0x0112, 0xF170, 2


class _MouseInput(ctypes.Structure):
    # Present only so the union has the size Windows expects.
    _fields_ = [
        ("dx", wintypes.LONG),
        ("dy", wintypes.LONG),
        ("mouseData", wintypes.DWORD),
        ("dwFlags", wintypes.DWORD),
        ("time", wintypes.DWORD),
        ("dwExtraInfo", ctypes.c_size_t),
    ]


class _KeyboardInput(ctypes.Structure):
    _fields_ = [
        ("wVk", wintypes.WORD),
        ("wScan", wintypes.WORD),
        ("dwFlags", wintypes.DWORD),
        ("time", wintypes.DWORD),
        ("dwExtraInfo", ctypes.c_size_t),
    ]


class _InputUnion(ctypes.Union):
    _fields_ = [("mi", _MouseInput), ("ki", _KeyboardInput)]


class Input(ctypes.Structure):
    _fields_ = [("type", wintypes.DWORD), ("u", _InputUnion)]


def build_inputs(keys: Keys) -> ctypes.Array[Input]:
    inputs = (Input * len(keys))()
    for item, (key, release) in zip(inputs, keys, strict=True):
        item.type = _KEYBOARD
        item.u.ki.wVk = key
        item.u.ki.dwFlags = (_EXTENDED if key in _EXTENDED_KEYS else 0) | (_KEYUP if release else 0)
    return inputs


def _send_input(keys: Keys) -> int:
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    inputs = build_inputs(keys)
    return int(user32.SendInput(len(inputs), inputs, ctypes.sizeof(Input)))


def _shell_execute(program: str) -> bool:
    shell32 = ctypes.WinDLL("shell32", use_last_error=True)
    shell32.ShellExecuteW.restype = ctypes.c_void_p
    result = shell32.ShellExecuteW(None, "open", program, None, None, 1)
    return (result or 0) > 32


def _screens_off() -> bool:
    """Every monitor off; the PC keeps running and any key or mouse move wakes them."""
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    user32.PostMessageW.argtypes = (
        wintypes.HWND,
        wintypes.UINT,
        wintypes.WPARAM,
        wintypes.LPARAM,
    )
    # Posted, not sent, so a hung window cannot hold the companion up.
    return bool(user32.PostMessageW(_BROADCAST, _SYSCOMMAND, _MONITOR_POWER, _OFF))


class Actions:
    def __init__(
        self,
        hotkey: Sequence[int] = (),
        send_input: Callable[[Keys], int] = _send_input,
        shell_execute: Callable[[str], bool] = _shell_execute,
        screens_off: Callable[[], bool] = _screens_off,
    ) -> None:
        self._hotkey = hotkey
        self._send_input = send_input
        self._shell_execute = shell_execute
        self._screens_off = screens_off

    def perform(self, key: str) -> bool:
        """Run the action for a button key. False if unknown or Windows refused."""
        match key:
            case "task":
                return self._chord(_CTRL, _SHIFT, _ESC) or self._shell_execute("taskmgr.exe")
            case "play":
                return self._chord(_PLAY_PAUSE)
            case "back":
                return self._chord(_PREVIOUS_TRACK)
            case "skip":
                return self._chord(_NEXT_TRACK)
            case "snip":
                return self._chord(_LWIN, _SHIFT, _S)
            case "screens":
                return self._screens_off()
            case "hotkey":  # config.toml may leave it empty
                return bool(self._hotkey) and self._chord(*self._hotkey)
        return False

    def _chord(self, *keys: int) -> bool:
        release = [(key, True) for key in reversed(keys)]
        events = [(key, False) for key in keys] + release
        sent = self._send_input(events)
        if sent == len(events):
            return True
        if sent:
            self._send_input(release)  # Never leave a key held down.
        return False
