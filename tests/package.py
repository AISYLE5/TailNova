"""Check the actual module ZIPs, including the embedded Binder DEX."""
from pathlib import Path
from zipfile import ZipFile
import sys

root = Path(__file__).resolve().parents[1]
manifest = set((root / "tools/module-files.txt").read_text().splitlines())
common = manifest | {"customize.sh", "service.sh", "uninstall.sh", "LICENSE", "THIRD-PARTY-NOTICES.md", "app/TailNova.apk",
                     "tailscale/clipboard/bridge.dex", "tailscale/bin/tb-guard-arm64"}
full = common | {"tailscale/bin/tailscaled-arm64"}


def check(path, expected):
    with ZipFile(path) as archive:
        entries = [n for n in archive.namelist() if not n.endswith("/")]
        if len(entries) != len(expected) or set(entries) != expected or archive.testzip():
            raise ValueError(f"Unexpected or corrupt entries in {path}: {set(entries) ^ expected}")
        for name in entries:
            if any(old in name for old in ("jq-arm64", "settings.sh", "scripts/tailscaled.", "ts-bypass", "keepalive.sh", "tailscaled.inotify", "tailscaled.clipboard")):
                raise ValueError(name)
        if [line for line in archive.read("module.prop").splitlines() if line.startswith(b"id=")] != [b"id=tailnova"]:
            raise ValueError("Unexpected module ID")
        guard = archive.read("tailscale/bin/tb-guard-arm64")
        if b"TN4 health" not in guard or b"TN4 admin" not in guard:
            raise ValueError("Incompatible guard protocol")
        if b"/data/adb/modules/tailnova" not in guard or b"/data/adb/modules_update/tailnova" not in guard:
            raise ValueError("Guard targets a different module")
        dex = archive.read("tailscale/clipboard/bridge.dex")
        if b"Lcom/aisyle/tailnova/ClipService;" not in dex or b"SystemClipboard;" not in dex or any(token in dex for token in (
                b"ClipDaemon;", b"ClipHttp;", b"ClipJobs;", b"LocalServerSocket;", b"Ljava/net/")):
            raise ValueError("Unexpected Binder DEX")
        if "tailscale/bin/tailscaled-arm64" in expected:
            core = archive.read("tailscale/bin/tailscaled-arm64")
            if any(name not in core for name in (b"com.aisyle.tailnova.ClipService",
                                                  b"com.aisyle.tailnova/.ReceiveNotifier",
                                                  b"com.aisyle.tailnova.RECEIVED")):
                raise ValueError("Core targets a different Android package")
            if b"/data/adb/modules/tailnova/disable" not in core:
                raise ValueError("Core targets a different module")
            # Short string comparisons can compile to inline integer comparisons.
            bridge = b"tailscale.com/feature/tailbridge."
            handlers = (b"(*service).handle", b"(*service).admin", b"(*service).deliver", b"maintenance")
            if b"TailNova-ABI-4" not in core or any(bridge + h not in core for h in handlers):
                raise ValueError("Incompatible core")
        print(f"{path.name}: {len(entries)} files, Binder DEX {len(dex)} bytes, PASS")
        return archive.read("app/TailNova.apk")


if __name__ == "__main__":
    slim_path, full_path = map(Path, sys.argv[1:])
    if check(slim_path, common) != check(full_path, full):
        raise ValueError("APK mismatch")
