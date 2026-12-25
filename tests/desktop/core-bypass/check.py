#!/usr/bin/env python3
"""Validate exact pinned private-core overlay and optionally run isolated Go fixtures.

Static validation is read-only and requires an already cached pinned Tailscale
module. The optional Go fixtures copy it to a TemporaryDirectory, never start
any system service or manipulate actual routes, and forbid dependency downloads.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
from tools.desktop.core import writable_module_copy, cache_identity


def overlays(source, system):
    files = {}
    for profile in (ROOT / "desktop" / system / "core-overlay.json",
                    ROOT / "feeds/desktop-cli-overlay.json", ROOT / "feeds/desktop-bypass-overlay.json"):
        for name, edits in json.loads(profile.read_text("utf8")).items():
            text = files.get(name, (source / name).read_text("utf8"))
            for old, new, count in edits:
                if text.count(old) != count:
                    raise ValueError(f"{system}: stale overlay {profile.name}: {name}")
                text = text.replace(old, new)
            files[name] = text
    return files


def check(source, system, gofmt):
    lock, _ = cache_identity(system)
    # The module cache is checksum-verified by core.prepare. Static validation
    # requires a caller-specified already cached checkout, no downloads.
    if not (source / "go.mod").read_text("utf8").startswith("module tailscale.com\n"):
        raise ValueError("not a Tailscale source checkout")
    for field in ("bypassOverlaySHA256", "bypassSHA256", "bypassRouterSHA256", "conflictGuardSHA256"):
        assert field in lock
    files = overlays(source, system)
    assert "TailNovaBypassRoutes []netip.Prefix" in files["ipn/prefs.go"]
    assert "tailnova-bypass-routes" in files["cmd/tailscale/cli/set.go"]
    assert "TailNovaPrepareRouteSwaps" in files["wgengine/router/osrouter/router_linux.go"]
    assert "TailNovaSystemRoutes(true)" in files["wgengine/router/osrouter/ifconfig_windows.go"]
    assert "TailNovaLocalRoutes()" in files["wgengine/router/osrouter/router_windows.go"]
    if gofmt:
        for name, text in files.items():
            if name.endswith(".go"):
                subprocess.run([str(gofmt)], input=text.encode("utf8"), stdout=subprocess.DEVNULL, check=True)
        for path in (ROOT / "desktop/common/core-bypass.go", ROOT / "desktop/common/core-bypass-router.go", HERE / "prefs.go.fixture", HERE / "router.go.fixture", ROOT / "desktop" / system / "core-conflict.go", HERE.parent / "core-conflict" / (system + ".go.fixture")):
            subprocess.run([str(gofmt)], input=path.read_bytes(), stdout=subprocess.DEVNULL, check=True)
    print(f"PASS {system}: exact core overlays, cache identity and Go source syntax")
    return files


def offline_env():
    return dict(os.environ, GOPROXY="off", GOSUMDB="off", GONOPROXY="none", GONOSUMDB="*", GOWORK="off", GOFLAGS="", GOTOOLCHAIN="local", GOMAXPROCS="2", CGO_ENABLED="0")


def cached_source(go):
    pin = json.loads((ROOT / "feeds/desktop-core.json").read_text("utf8"))
    meta = json.loads(subprocess.check_output([str(go), "mod", "download", "-json", "tailscale.com@v" + pin["version"]], cwd=ROOT, env=offline_env()))
    if meta.get("Version") != "v" + pin["version"] or meta.get("Sum") != pin["moduleSum"]:
        raise ValueError("Pinned Tailscale module version/checksum mismatch")
    return Path(meta["Dir"])


def tests(source, system, files, go, go_test=False, cli_build=False):
    with tempfile.TemporaryDirectory(prefix="tailnova-bypass-test-") as tmp:
        stage = Path(tmp) / "source"
        writable_module_copy(source, stage)
        for name, text in files.items():
            (stage / name).write_bytes(text.encode("utf8"))
        copy = [(ROOT / "desktop/common/core-bypass.go", "ipn/ipnlocal/tailnova_bypass.go"),
                (ROOT / "desktop/common/core-bypass-router.go", "wgengine/router/tailnova_bypass.go"),
                (HERE / "prefs.go.fixture", "ipn/ipnlocal/tailnova_bypass_test.go"),
                (HERE / "router.go.fixture", "wgengine/router/tailnova_bypass_test.go"),
                (ROOT / "desktop/common/accountflow.go", "cmd/tailscale/cli/tailnova_account.go"),
                (ROOT / "desktop" / system / "core-conflict.go", "cmd/tailscaled/tailnova_conflict_" + system + ".go"),
                (HERE.parent / "core-conflict" / (system + ".go.fixture"), "cmd/tailscaled/tailnova_conflict_" + system + "_test.go")]
        if system == "windows":
            copy.append((ROOT / "desktop/windows/core-drive.go", "cmd/tailscaled/tailnova_drive_windows.go"))
        for src, dest in copy:
            shutil.copyfile(src, stage / dest)
        pattern = "^TestTailNova(Bypass|DriveProfileRegistration|Conflict)" if system == "windows" else "^TestTailNova(Bypass|Conflict)"
        if go_test:
            packages = ["./ipn/ipnlocal", "./wgengine/router", "./cmd/tailscaled", "./net/dns"]
            if system == "linux":
                packages += ["./util/linuxfw", "./wgengine/router/osrouter"]
            subprocess.run([str(go), "test", "-p=1", "-count=1", "-timeout=120s", "-mod=readonly",
                            "-tags=ts_omit_clientupdate", "-run", pattern, *packages], cwd=stage, env=offline_env(), check=True)
        if cli_build:
            subprocess.run([str(go), "build", "-p=1", "-mod=readonly", "-tags=ts_omit_clientupdate", "-o", str(Path(tmp) / ("tailscale.exe" if system == "windows" else "tailscale")), "./cmd/tailscale"], cwd=stage, env=offline_env(), check=True)
            print(f"PASS {system}: private CLI compiles")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, nargs="?", help="cached pinned module path; auto-detect and validate when omitted")
    parser.add_argument("--system", choices=("windows", "linux", "both"), default="both")
    parser.add_argument("--go-test", action="store_true", help="opt in to native, offline, low-concurrency Go fixture compilation")
    parser.add_argument("--cli-build", action="store_true", help="opt in to isolated private CLI compile, without running it")
    args = parser.parse_args()
    go = os.environ.get("GO") or shutil.which("go") or ROOT / ("build/toolchain/go/bin/go.exe" if os.name == "nt" else "build/toolchain/go/bin/go")
    gofmt = shutil.which("gofmt") or Path(go).with_name("gofmt.exe" if os.name == "nt" else "gofmt")
    if not Path(gofmt).is_file():
        raise FileNotFoundError("gofmt required for static Go syntax check")
    source = args.source or cached_source(go)
    for system in (("windows", "linux") if args.system == "both" else (args.system,)):
        files = check(source, system, gofmt)
        if (args.go_test or args.cli_build) and system == ("windows" if os.name == "nt" else "linux"):
            tests(source, system, files, go, args.go_test, args.cli_build)


if __name__ == "__main__":
    main()
