"""Run PlatformIO from the local venv: hidden, below-normal priority, local core dir.

Usage: .venv/Scripts/python tools/pio.py run
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
env = dict(os.environ, PLATFORMIO_CORE_DIR=str(ROOT.parent / ".platformio"),
           PYTHONIOENCODING="utf-8")
flags = 0
if os.name == "nt":
    flags = subprocess.BELOW_NORMAL_PRIORITY_CLASS | subprocess.CREATE_NO_WINDOW
exe = ROOT / ".venv" / ("Scripts/pio.exe" if os.name == "nt" else "bin/pio")
sys.stdout.flush()
sys.exit(subprocess.call([str(exe), *sys.argv[1:]], cwd=ROOT, env=env, creationflags=flags,
                         stdin=subprocess.DEVNULL, stdout=sys.stdout, stderr=sys.stderr))
