"""Starts the PC program and starts it again if it dies. This is what the Windows task runs."""

import os
import subprocess
import sys
import time
from collections.abc import Callable
from pathlib import Path

_WAIT, _LONGEST_WAIT = 3.0, 60.0  # seconds before the next start
_STEADY = 600.0  # ran this long: the next failure is a new one


def keep(
    run: Callable[[], int],
    note: Callable[[int], None],
    sleep: Callable[[float], None] = time.sleep,
    clock: Callable[[], float] = time.monotonic,
) -> None:
    """Until it ends by itself, which it does without an error."""
    wait = _WAIT
    while True:
        began = clock()
        code = run()
        if code == 0:
            return
        if clock() - began >= _STEADY:
            wait = _WAIT
        note(code)
        sleep(wait)
        wait = min(wait * 2, _LONGEST_WAIT)


def main() -> None:
    here = Path(__file__).resolve().parent
    log = here.parent / "data" / "restarts.log"

    def note(code: int) -> None:
        try:
            if log.exists() and log.stat().st_size > 100_000:
                log.unlink()
            with log.open("a", encoding="utf-8") as file:
                file.write(f"{time.strftime('%F %T')} ended with {code:#x}, starting again\n")
        except OSError:
            pass  # starting again matters more

    command = [sys.executable, str(here / "app.py"), "--keeper", str(os.getpid())]
    command += sys.argv[1:]
    keep(lambda: subprocess.call(command, cwd=here), note)


if __name__ == "__main__":
    main()
