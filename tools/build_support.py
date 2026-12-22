"""Shared paths and subprocess helpers for local packaging."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
IS_WINDOWS = sys.platform == "win32"


def require(path):
    if not path.is_file() or not path.stat().st_size:
        raise FileNotFoundError(f"缺少构建依赖: {path}")
    return path


def tool(name, *candidates):
    for path in candidates:
        if path.is_file():
            return path
    found = shutil.which(name)
    if not found:
        raise FileNotFoundError(f"找不到 {name}，请检查本地 build 目录或 PATH")
    return Path(found)


def run(*args, cwd=ROOT, env=None, capture=False, data=None):
    result = subprocess.run(list(map(str, args)), cwd=cwd, env=env, input=data,
                            stdout=subprocess.PIPE if capture else None, check=True)
    if capture:
        return result.stdout.decode("utf-8", "replace")


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest() if hasattr(hashlib, "file_digest") else hashlib.sha256(f.read()).hexdigest()
