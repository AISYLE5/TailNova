"""Preheat verified pinned core dependencies before offline desktop fixtures."""
import sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.desktop.core import warm_core_cache
if __name__ == "__main__": warm_core_cache()
