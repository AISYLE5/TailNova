#!/usr/bin/env python3
"""Opt-in pinned Tailscale WebDAV tests, using only generated local fixtures."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[3]
TESTS = ("TestDirectoryListing", "TestFileManipulation", "TestPermissions", "TestUnicodeRoundTrip")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("checkout", type=Path, help="Prepared pinned Tailscale checkout, dependencies already cached")
    args = p.parse_args()
    checkout = args.checkout.resolve(strict=True)
    if not (checkout / "go.mod").read_text("utf8").startswith("module tailscale.com\n"):
        raise ValueError("Not a Tailscale checkout")
    expected = {json.loads((ROOT / path).read_text("utf8"))["version"]
                for path in ("desktop/core-lock.json", "feeds/android-core-update.json")}
    version = (checkout / "VERSION.txt").read_text("utf8").strip()
    if version not in expected:
        raise ValueError(f"Not a currently pinned Tailscale version: {version}")
    if not (checkout / "drive/driveimpl/drive_test.go").is_file():
        raise ValueError("Pinned native WebDAV tests unavailable")
    go = shutil.which("go") or ROOT / ("build/toolchain/go/bin/go.exe" if os.name == "nt" else "build/toolchain/go/bin/go")
    # No downloads, toolchain fetch or writes to the upstream source checkout.
    env = dict(os.environ, GOWORK="off", GOTOOLCHAIN="local", GOFLAGS="", GOPROXY="off", GOSUMDB="off", GONOPROXY="none", GONOSUMDB="*")
    pattern = "^(" + "|".join(TESTS) + ")$"
    result = subprocess.run([str(go), "test", "-mod=readonly", "-count=1", "-timeout=3m", "-v", "-run", pattern, "./drive/driveimpl"],
                            cwd=checkout, env=env, text=True, errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode or any(f"--- PASS: {name} (" not in result.stdout for name in TESTS):
        raise RuntimeError("Native WebDAV tests failed or were missing:\n" + result.stdout)
    print(f"PASS pinned Tailscale {version}: " + ", ".join(TESTS))


if __name__ == "__main__":
    main()
