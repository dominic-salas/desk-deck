"""Where the companion keeps its files: beside the code, so they are easy to find and delete.
Whoever writes to DATA creates the folder.
"""

from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "data"
CONFIG = ROOT / "config.toml"
