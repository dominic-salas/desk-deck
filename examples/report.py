"""Report flags from any Python program that runs an AI. Needs no packages.

    from report import job

    with job("agent"):          # "working" now, "ready" at the end, "stopped" on an error
        answer = my_agent.run(task)

Call flag("agent", "needs_you") when it waits for you. "agent" is an id from config.toml.
"""

import json
import urllib.request
from collections.abc import Iterator
from contextlib import contextmanager

URL = "http://127.0.0.1:8765/ai"


def flag(source_id: str, state: str) -> bool:
    """Whether the desk deck took it. A program that is not running must not stop your AI."""
    request = urllib.request.Request(
        URL,
        json.dumps({"id": source_id, "state": state}).encode(),
        {"Content-Type": "application/json"},
    )
    try:
        with urllib.request.urlopen(request, timeout=2):
            return True
    except OSError:
        return False


@contextmanager
def job(source_id: str) -> Iterator[None]:
    flag(source_id, "working")
    try:
        yield
    except BaseException:
        flag(source_id, "stopped")
        raise
    flag(source_id, "ready")


if __name__ == "__main__":
    import sys

    if len(sys.argv) != 3:
        sys.exit("Usage: python report.py <id> <working|ready|needs_you|stopped|idle>")
    sys.exit(0 if flag(*sys.argv[1:]) else "Not taken. Is the PC program running, and the id known?")
