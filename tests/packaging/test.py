#!/usr/bin/env python3
"""Offline packaging fixtures and read-only verification of published products."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT))
from tools.package import version_info
from tools.desktop.core import digest


def fixture_scripts():
    desktop = HERE.parent / "desktop"
    return [HERE / name for name in ("desktop-core.py", "package-cli.py", "cache-clean.py", "artifact-fixture.py")] + [
        HERE.parent / "android/artifact-fixture.py", desktop / "linux/deb-layout.py", desktop / "taildrive/tutorial.py"]


def offline():
    for script in fixture_scripts():
        print(f"==> {script.relative_to(ROOT)}", flush=True)
        subprocess.run([sys.executable, str(script)], cwd=ROOT, check=True)


def groups(version):
    if not re.fullmatch(r"\d+(?:\.\d+){1,3}(?:[-+][\w.-]+)?", version):
        raise ValueError("Invalid release version")
    stem = f"TailNova-{version}"
    return {
        "android": [f"{stem}.apk", f"{stem}.zip", f"{stem}-full.zip"],
        "windows": [f"{stem}-{arch}.exe" for arch in ("amd64", "arm64")],
        "linux": [f"{stem}-{arch}.deb" for arch in ("amd64", "arm64")],
    }


def verify_manifest(path, names, hashes):
    found = {}
    for line in path.read_text("ascii").splitlines():
        match = re.fullmatch(r"([0-9a-f]{64})  (.+)", line)
        if not match or match[2] in found:
            raise ValueError(f"Malformed or duplicate manifest entry: {path.name}: {line}")
        found[match[2]] = match[1]
    expected = {name: hashes[name] for name in names}
    if found != expected:
        raise ValueError(f"Manifest mismatch: {path.name}")


def check_archive(path):
    with zipfile.ZipFile(path) as archive:
        if not archive.infolist():
            raise ValueError(f"Empty archive: {path.name}")
        bad = archive.testzip()
        if bad is not None:
            raise ValueError(f"Invalid CRC: {path.name}: {bad}")


def artifacts(dist, version):
    sets = groups(version)
    names = [n for group in sets.values() for n in group]
    hashes = {}
    for name in names:
        path = dist / name
        with path.open("rb") as stream:
            header = stream.read(8)
        if path.suffix in (".apk", ".zip"):
            check_archive(path)
        elif path.suffix == ".exe" and header[:2] != b"MZ":
            raise ValueError(f"Not a Windows image: {name}")
        elif path.suffix == ".deb" and header != b"!<arch>\n":
            raise ValueError(f"Not a Debian archive: {name}")
        hashes[name] = digest(path)
    sets[""] = names
    if (dist / f"SHA256SUMS-{version}-apk.txt").exists():
        sets["apk"] = [sets["android"][0]]
    for group, group_names in sets.items():
        suffix = f"-{group}" if group else ""
        verify_manifest(dist / f"SHA256SUMS-{version}{suffix}.txt", group_names, hashes)
    print(f"PASS {len(names)} published artifacts, archive CRC and {len(sets)} manifests ({version})")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("mode", choices=("offline", "artifacts"), nargs="?", default="offline")
    p.add_argument("--dist", type=Path, default=ROOT / "dist")
    p.add_argument("--version", default=None)
    args = p.parse_args()
    if args.mode == "offline":
        offline()
    else:
        artifacts(args.dist, args.version or version_info()[0])


if __name__ == "__main__":
    main()
