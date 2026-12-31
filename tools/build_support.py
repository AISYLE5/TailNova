"""Shared paths and subprocess helpers for local packaging."""
import hashlib
from pathlib import Path
import re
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


def digest_stream(stream):
    h = hashlib.sha256()
    for block in iter(lambda: stream.read(1 << 20), b""):
        h.update(block)
    return h.hexdigest()


def digest(path):
    with path.open("rb") as f:
        return digest_stream(f)


def version_tuple(value):
    if not re.fullmatch(r"(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}", value):
        raise ValueError(f"Expected stable x.y.z version: {value}")
    return tuple(map(int, value.split(".")))


def go_tool():
    found = shutil.which("go")
    if found:
        return Path(found)
    return require(BUILD / "toolchain/go/bin" / ("go.exe" if IS_WINDOWS else "go"))
