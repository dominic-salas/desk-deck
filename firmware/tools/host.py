"""Build and run the host tests and screenshots with zig c++.

Usage: .venv/Scripts/python tools/host.py [test|render|all]
Needs ArduinoJson from a prior `tools/pio.py run`.
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / ".pio" / "host"
SHOTS = ROOT / "screenshots"
JSON = ROOT / ".pio" / "libdeps" / "E32R28T" / "ArduinoJson" / "src"
FLAGS = subprocess.BELOW_NORMAL_PRIORITY_CLASS | subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0


def run(cmd):
    done = subprocess.run([str(c) for c in cmd], cwd=ROOT, creationflags=FLAGS,
                          stdin=subprocess.DEVNULL, capture_output=True, text=True)
    print(done.stdout + done.stderr, end="")
    if done.returncode:
        sys.exit(done.returncode)


def build(name, sources):
    BUILD.mkdir(parents=True, exist_ok=True)
    exe = BUILD / (name + (".exe" if os.name == "nt" else ""))
    run([sys.executable, "-m", "ziglang", "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
         "-I", "lib/core/src", "-isystem", JSON,
         *sorted((ROOT / "lib" / "core" / "src").glob("*.cpp")), *sources, "-o", exe])
    return exe


def main():
    what = sys.argv[1] if len(sys.argv) > 1 else "all"
    if what in ("test", "all"):
        run([build("tests", sorted((ROOT / "tests").glob("*.cpp")))])
    if what in ("render", "all"):
        from PIL import Image

        SHOTS.mkdir(exist_ok=True)
        run([build("render", [ROOT / "tools" / "render.cpp"]), SHOTS])
        for ppm in sorted(SHOTS.glob("*.ppm")):
            Image.open(ppm).save(ppm.with_suffix(".png"))
            ppm.unlink()


main()
