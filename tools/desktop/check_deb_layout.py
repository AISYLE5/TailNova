#!/usr/bin/env python3
"""Reject Debian payloads whose public installation directories are inaccessible."""
from pathlib import Path
import subprocess
import sys
import tarfile

REQUIRED = {".", "usr", "usr/bin", "usr/lib/tailnova", "usr/lib/tailnova/core",
            "usr/share/applications", "usr/lib/systemd/system"}
REMOVED_EXTENSION_DIR = "usr/share/nautilus-python"
RETIRED_SELECTOR = "usr/lib/tailnova/tailnova-backend"
RETIRED_DRIVE = "usr/lib/tailnova/taildrive.py"

def check_stream(stream):
    seen = set()
    with tarfile.open(fileobj=stream, mode="r|") as tar:
        for member in tar:
            name = member.name.removeprefix("./").rstrip("/") or "."
            if name == RETIRED_DRIVE:
                raise ValueError("Retired Python Taildrive helper remains in DEB: " + name)
            if name == RETIRED_SELECTOR:
                raise ValueError("Retired backend selector remains in DEB: " + name)
            if name == REMOVED_EXTENSION_DIR or name.startswith(REMOVED_EXTENSION_DIR + "/"):
                raise ValueError("Removed file-manager extension remains in DEB: " + name)
            if not member.isdir() or not (name in {".", "usr"} or name.startswith("usr/")):
                continue
            seen.add(name)
            if (member.mode & 0o7777, member.uid, member.gid) != (0o755, 0, 0):
                raise ValueError(f"Non-public directory in DEB: {name} ({member.mode:o}, {member.uid}:{member.gid})")
    missing = REQUIRED - seen
    if missing:
        raise ValueError("Missing required installation directory: " + ", ".join(sorted(missing)))

def check(path):
    with subprocess.Popen(["dpkg-deb", "--fsys-tarfile", str(path)], stdout=subprocess.PIPE) as p:
        try:
            check_stream(p.stdout)
            while p.stdout.read(65536):
                pass
        except BaseException:
            p.kill()
            raise
        if p.wait():
            raise ValueError("Cannot read Debian payload")
    print("PASS public Debian directory layout:", Path(path).name)

if __name__ == "__main__":
    for path in sys.argv[1:]:
        check(Path(path))
