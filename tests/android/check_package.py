"""Validate the built module ZIPs and their embedded Binder DEX."""
from io import BytesIO
from pathlib import Path
import re
import sys
from zipfile import ZipFile

from check_core import CORE_FEED_PATH, CORE_RELEASE_PATH, check_android_elf

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = set((ROOT / "tools/android/module-files.txt").read_text("utf-8").splitlines())
COMMON = MANIFEST | {
    "customize.sh", "service.sh", "uninstall.sh", "LICENSE",
    "app/TailNova.apk", "tailscale/clipboard/bridge.dex",
    "tailscale/bin/tn-guard-arm64", "tailscale/bin/tn-verify-arm64",
}
FULL = COMMON | {"tailscale/bin/tailscaled-arm64"}

FORBIDDEN_FILES = (
    "jq-arm64", "settings.sh", "scripts/tailscaled.", "ts-bypass",
    "keepalive.sh", "tailscaled.inotify", "tailscaled.clipboard",
)
FORBIDDEN_DEX = (
    b"ClipDaemon;", b"ClipHttp;", b"ClipJobs;", b"LocalServerSocket;", b"Ljava/net/",
)


def read_archive(path):
    with ZipFile(path) as archive:
        entries = [name for name in archive.namelist() if not name.endswith("/")]
        if len(entries) != len(set(entries)) or archive.testzip():
            raise ValueError(f"Unexpected or corrupt entries in {path}")
        return {name: archive.read(name) for name in entries}


def check(path, expected):
    files = read_archive(path)
    if set(files) != expected:
        extra = sorted(set(files) - expected)
        missing = sorted(expected - set(files))
        raise ValueError(f"Unexpected entries in {path}: extra={extra}, missing={missing}")
    for name in files:
        if any(old in name for old in FORBIDDEN_FILES):
            raise ValueError(f"Legacy file in {path}: {name}")

    module_id = [line for line in files["module.prop"].splitlines() if line.startswith(b"id=")]
    if module_id != [b"id=tailnova"]:
        raise ValueError("Unexpected module ID")
    update_json = [line for line in files["module.prop"].splitlines() if line.startswith(b"updateJson=")]
    if update_json != [b"updateJson=https://raw.githubusercontent.com/AISYLE5/TailNova/main/feeds/android-module-update.json"]:
        raise ValueError("Unexpected Android module update feed")
    if CORE_FEED_PATH not in files["customize.sh"] or CORE_RELEASE_PATH.rstrip(b"/") not in files["customize.sh"]:
        raise ValueError("Module does not use the current Android core update feed")

    if b"TailNova-ABI-1 " not in files["customize.sh"] or b"_abi1_r" not in files["customize.sh"] or b"tn-verify" not in files["customize.sh"]:
        raise ValueError("Installer ABI does not match the release channel")
    with ZipFile(BytesIO(files["app/TailNova.apk"])) as apk:
        if not any(b"TailNova-ABI-1\0" in apk.read(name)
                   for name in apk.namelist() if re.fullmatch(r"classes\d*\.dex", name)):
            raise ValueError("APK targets a different core ABI")

    check_android_elf(files["tailscale/bin/tn-verify-arm64"], "tn-verify")
    guard = files["tailscale/bin/tn-guard-arm64"]
    check_android_elf(guard, "tn-guard")
    if b"TN1 policy-sync" not in guard or b"TN1 admin" not in guard:
        raise ValueError("Incompatible guard protocol")
    if re.search(rb"TN[0-9]+ health", guard) or b"TS_HEALTH_CYCLES" in guard:
        raise ValueError("Obsolete custom Android health code in guard")
    if b"/data/adb/modules/tailnova" not in guard or b"/data/adb/modules_update/tailnova" not in guard:
        raise ValueError("Guard targets a different module")

    dex = files["tailscale/clipboard/bridge.dex"]
    if len(dex) < 112 or not re.fullmatch(rb"dex\n[0-9]{3}\x00", dex[:8]):
        raise ValueError("Invalid Binder DEX magic")
    if b"Lcom/aisyle/tailnova/ClipService;" not in dex or b"SystemClipboard;" not in dex:
        raise ValueError("Unexpected Binder DEX")
    if any(token in dex for token in FORBIDDEN_DEX):
        raise ValueError("Legacy network code in Binder DEX")

    if "tailscale/bin/tailscaled-arm64" in files:
        core = files["tailscale/bin/tailscaled-arm64"]
        check_android_elf(core, "tailscaled")
        required_strings = (
            b"com.aisyle.tailnova.ClipService",
            b"com.aisyle.tailnova/.ReceiveNotifier",
            b"com.aisyle.tailnova.RECEIVED",
            b"/data/adb/modules/tailnova/disable",
            CORE_FEED_PATH, CORE_RELEASE_PATH,
            b"tailscale.com/drive/driveimpl.(*FileSystemForLocal).HandleConn",
            b"tailscale.com/feature/tailnova.networkDocument",
        )
        if not re.search(rb"TailNova-ABI-1(?![0-9])", core) or any(token not in core for token in required_strings):
            raise ValueError("Core targets a different application or module")
        if b"tailscale.com/feature/tailnova.(*service).taildrive" in core:
            raise ValueError("Obsolete file management bridge in core")
        if re.search(rb"TN[0-9]+ health", core) or any(token in core for token in (
            b"tailscale.com/feature/tailnova.inspectHealth", b"tailscale.com/feature/tailnova.(*healthCache).")):
            raise ValueError("Obsolete custom Android health code in core")
        # Short string comparisons can compile to inline integer comparisons.
        bridge = b"tailscale.com/feature/tailnova."
        handlers = (
            b"(*service).handle", b"(*service).admin",
            b"(*service).deliver", b"maintenance",
        )
        if any(bridge + handler not in core for handler in handlers):
            raise ValueError("Incompatible core")

    print(f"{path.name}: {len(files)} files, bridge.dex {len(dex)} bytes")
    return files["app/TailNova.apk"]


def main(argv):
    if len(argv) not in (2, 3):
        raise SystemExit(f"usage: {Path(__file__).name} SLIM_ZIP FULL_ZIP [APK]")
    slim, full = map(Path, argv[:2])
    apk = check(slim, COMMON)
    if apk != check(full, FULL):
        raise ValueError("APK mismatch")
    if len(argv) == 3 and apk != Path(argv[2]).read_bytes():
        raise ValueError("Standalone APK differs from module APK")
    print("PASS check_package")


if __name__ == "__main__":
    main(sys.argv[1:])
