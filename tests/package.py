"""Check the actual module ZIPs, including the embedded Binder DEX."""
from pathlib import Path
from zipfile import ZipFile
import sys

root = Path(__file__).resolve().parents[1]
manifest = set((root / "tools/module-files.txt").read_text().splitlines())
common = manifest | {"LICENSE", "THIRD-PARTY-NOTICES.md", "app/TailNova.apk",
                     "tailscale/clipboard/bridge.dex", "tailscale/bin/tb-guard-arm64"}
full = common | {"tailscale/bin/tailscaled-arm64", "tailscale/bin/jq-arm64"}


def check(path, expected):
    with ZipFile(path) as archive:
        entries = [n for n in archive.namelist() if not n.endswith("/")]
        if len(entries) != len(expected) or set(entries) != expected or archive.testzip():
            raise ValueError(f"Unexpected or corrupt entries in {path}: {set(entries) ^ expected}")
        for name in entries:
            if any(old in name for old in ("ts-bypass", "keepalive.sh", "tailscaled.inotify", "tailscaled.clipboard")):
                raise ValueError(name)
        guard = archive.read("tailscale/bin/tb-guard-arm64")
        if b"TN3 health" not in guard or b"TN3 " not in guard:
            raise ValueError("Incompatible guard protocol")
        dex = archive.read("tailscale/clipboard/bridge.dex")
        if b"SystemClipboard;" not in dex or any(token in dex for token in (
                b"ClipDaemon;", b"ClipHttp;", b"ClipJobs;", b"LocalServerSocket;", b"Ljava/net/")):
            raise ValueError("Unexpected Binder DEX")
        if "tailscale/bin/tailscaled-arm64" in expected:
            core = archive.read("tailscale/bin/tailscaled-arm64")
            if b"TailNova-ABI-3" not in core or b"tailscale.com/feature/tailbridge.(*service).handle" not in core:
                raise ValueError("Incompatible core")
        print(f"{path.name}: {len(entries)} files, Binder DEX {len(dex)} bytes, PASS")
        return archive.read("app/TailNova.apk")


if __name__ == "__main__":
    slim_path, full_path = map(Path, sys.argv[1:])
    if check(slim_path, common) != check(full_path, full):
        raise ValueError("APK mismatch")
