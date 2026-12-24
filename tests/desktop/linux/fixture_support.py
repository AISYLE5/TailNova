"""Shared Linux Taildrive test helpers; no third-party dependencies."""
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path
import os

SUITE = Path(__file__).resolve().parent
ROOT = SUITE.parents[2]


def load_taildrive():
    spec = spec_from_file_location("taildrive_under_test", ROOT / "desktop/linux/taildrive.py")
    module = module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def offline(*args, **kwargs):
    raise AssertionError("unexpected real service, network or subprocess call")


def skip(reason):
    print(f"SKIP {reason}")
    raise SystemExit(77)


def require_desktop_user():
    if os.getuid() == 0:
        skip("desktop-user helper requires non-root execution")
