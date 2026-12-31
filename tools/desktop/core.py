"""Build/cache a pinned, platform-specific desktop core. No downloads at install time."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.build_support import BUILD, ROOT, digest, go_tool, version_tuple
from tools.core_overlay import overlay_files as exact_overlays

LOCK = ROOT / "desktop/core-lock.json"
CACHE = BUILD / "seed-bin/desktop"
CORE_PROTOCOL = 1
CORE_REVISION = json.loads((ROOT / "tools/core-revisions.json").read_text("utf8"))["desktop"]


def names(system):
    suffix = ".exe" if system == "windows" else ""
    return ["tailscale" + suffix, "tailscaled" + suffix, "LICENSE", "THIRD-PARTY.md"] + (
        ["wintun.dll", "WINTUN-LICENSE.txt"] if suffix else [])


def verify_windows_pe(path, arch):
    expected={"amd64":0x8664,"arm64":0xaa64}[arch]
    with path.open("rb") as fp:
        head=fp.read(64)
        if len(head)!=64 or head[:2]!=b"MZ": raise ValueError(f"Not PE: {path}")
        off=int.from_bytes(head[60:64],"little")
        if not 64<=off<=path.stat().st_size-26: raise ValueError(f"Invalid PE header: {path}")
        fp.seek(off);h=fp.read(26)
        if h[:4]!=b"PE\0\0" or int.from_bytes(h[4:6],"little")!=expected or h[24:26]!=b"\x0b\x02":
            raise ValueError(f"Not a native Windows {arch} PE32+ image: {path}")

def verify(seed, system, arch, lock):
    meta = json.loads((seed / "seed.json").read_text("utf-8"))
    expected = names(system)
    if (type(meta.get("protocol")) is not int or meta["protocol"] != CORE_PROTOCOL or meta.get("revision") != CORE_REVISION or meta.get("lock") != lock or meta.get("target") != [system, arch]
            or set(meta.get("sha256", {})) != set(expected)
            or any(digest(seed / name) != meta["sha256"][name] for name in expected)):
        raise ValueError(f"Invalid desktop seed: {seed}")
    verify_architecture(seed, system, arch)


def verify_architecture(seed, system, arch):
    # Reject wrong-architecture executables, even if a local seed was mislabeled.
    for name in names(system)[:2] + (["wintun.dll"] if system == "windows" else []):
        if system == "windows":
            verify_windows_pe(seed / name, arch)
        else:
            with (seed / name).open("rb") as fp:
                head = fp.read(64)
            if head[:6] != b"\x7fELF\x02\x01" or int.from_bytes(head[18:20], "little") != {"amd64":62, "arm64":183}[arch]:
                raise ValueError(f"Wrong Linux architecture: {name}")



def writable_module_copy(src, dest):
    """Preserve a private build tree, not the Go cache's read-only directories."""
    # Directory metadata is copied even with copy_function=copyfile. An explicit
    # mkdir per directory avoids inheriting 0555; private files need no exec bits.
    dest.mkdir(mode=0o700)
    for entry in src.iterdir():
        target = dest / entry.name
        if entry.is_dir():
            writable_module_copy(entry, target)
        else:
            shutil.copyfile(entry, target)


def core_inputs(system):
    if system not in {"windows", "linux"}:
        raise ValueError("Unsupported desktop core system")
    desktop = ROOT / "desktop"
    profiles = [
        (system + "OverlaySHA256", desktop / system / "core-overlay.json"),
        ("cliOverlaySHA256", ROOT / "desktop/common/core-cli-overlay.json"),
        ("stateOverlaySHA256", ROOT / "tools/common/core/state-overlay.json"),
        ("routeEventsOverlaySHA256", ROOT / "tools/common/core/route-events-overlay.json"),
        ("driveOverlaySHA256", ROOT / "tools/common/core/drive-overlay.json"),
        ("bypassOverlaySHA256", ROOT / "desktop/common/core-bypass-overlay.json"),
        ("bypassPlatformOverlaySHA256", desktop / system / "core-bypass-platform.json"),
        ("sessionOverlaySHA256", ROOT / "tools/common/core/session-overlay.json"),
    ]
    sources = [
        ("stateModelSHA256", ROOT / "tools/common/core/state.go", "tnstate/state.go"),
        ("stateTestsSHA256", ROOT / "tools/common/core/state_test.go", "tnstate/state_test.go"),
        ("sessionSHA256", ROOT / "tools/common/core/session.go", "ipn/ipnlocal/tailnova_session.go"),
        ("sessionTestSHA256", ROOT / "tools/common/core/session_test.go", "ipn/ipnlocal/tailnova_session_test.go"),
        ("sessionPlatformSHA256", desktop / "common/core-session-platform.go", "ipn/ipnlocal/tailnova_session_platform.go"),
        ("prefCoreSHA256", ROOT / "tools/common/core/preferences.go", "ipn/ipnlocal/tailnova_preferences.go"),
        ("prefAPISHA256", ROOT / "tools/common/core/preferences-api.go", "ipn/localapi/tailnova_preferences.go"),
        ("prefCLISHA256", desktop / "common/core-pref-cli.go", "cmd/tailscale/cli/tailnova_pref.go"),
        ("hostinfoAppSHA256", ROOT / "tools/common/core/app.go", "hostinfo/tailnova_app.go"),
        ("inboxCoreSHA256", ROOT / "tools/common/core/inbox.go", "feature/taildrop/tailnova_inbox.go"),
        ("inboxUnixSHA256", ROOT / "tools/common/core/inbox-unix.go", "feature/taildrop/tailnova_inbox_unix.go"),
        ("inboxWindowsSHA256", ROOT / "tools/common/core/inbox-windows.go", "feature/taildrop/tailnova_inbox_windows.go"),
        ("inboxFixtureSHA256", ROOT / "tools/common/core/inbox-test.go", "feature/taildrop/tailnova_inbox_test.go"),
        ("driveApiSHA256", ROOT / "tools/common/core/drive-api.go", "ipn/localapi/tailnova_drive.go"),
        ("driveApiTestSHA256", ROOT / "tools/common/core/drive-api_test.go", "ipn/localapi/tailnova_drive_test.go"),
        ("driveTestsSHA256", ROOT / "tools/common/core/drive-account_test.go", "ipn/ipnlocal/tailnova_drive_account_test.go"),
        ("stateEndpointSHA256", desktop / "common/core-status.go", "ipn/localapi/tailnova_status.go"),
        ("stateEndpointTestSHA256", desktop / "common/core-status_test.go", "ipn/localapi/tailnova_status_test.go"),
        ("inboxBindingSHA256", ROOT / "tools/common/core/taildrop-binding.go", "feature/taildrop/tailnova_binding.go"),
        ("inboxBindingTestSHA256", ROOT / "tools/common/core/taildrop-binding_test.go", "feature/taildrop/tailnova_binding_test.go"),
        ("driveAccountSHA256", ROOT / "tools/common/core/drive-account.go", "ipn/ipnlocal/tailnova_drive_account.go"),
        ("accountFlowSHA256", desktop / "common/accountflow.go", "cmd/tailscale/cli/tailnova_account.go"),
        ("accountFlowTestSHA256", desktop / "common/accountflow_test.go", "cmd/tailscale/cli/tailnova_account_test.go"),
        ("bypassParserSHA256", ROOT / "tools/android/core/bridge/config.go", "tnpolicy/config.go"),
        ("bypassPolicySHA256", desktop / "common/core-policy.go", "tnpolicy/desktop.go"),
        ("bypassSHA256", desktop / "common/core-bypass.go", "ipn/ipnlocal/tailnova_bypass.go"),
        ("bypassRouterSHA256", desktop / "common/core-bypass-router.go", "wgengine/router/tailnova_bypass.go"),
        ("conflictGuardSHA256", desktop / system / "core-conflict.go", f"cmd/tailscaled/tailnova_conflict_{system}.go"),
    ]
    if system == "windows":
        sources.extend([("bypassWindowsSHA256", desktop / "windows/core-policy.go", "tnpolicy/desktop_windows.go"), ("bypassWindowsFirewallSHA256", desktop / "windows/firewall-bypass.go", "wf/tailnova_bypass_windows.go")])
        sources.append(("driveSHA256", desktop / system / "core-drive.go", "cmd/tailscaled/tailnova_drive_windows.go"))
    if system == "linux":
        sources.extend([
            ("bypassRulesSHA256", ROOT / "tools/android/core/bridge/rules_linux.go", "tnpolicy/rules_linux.go"),
            ("bypassLinuxSHA256", desktop / "linux/core-policy.go", "tnpolicy/desktop_linux.go"),
            ("bypassLinuxFirewallSHA256",desktop / "linux/firewall-bypass.go","util/linuxfw/tailnova_bypass_linux.go"),
        ])
    return profiles, sources


def cache_identity(system):
    profiles, sources = core_inputs(system)
    lock = json.loads(LOCK.read_text("utf-8"))
    version_tuple(lock["version"])
    # Every actual injected source and exact overlay participates in the key.
    lock["protocol"] = CORE_PROTOCOL
    lock["revision"] = CORE_REVISION
    lock[system + "BuildTags"] = "ts_omit_clientupdate"
    lock["overlayToolSHA256"] = digest(ROOT / "tools/core_overlay.py")
    lock.update({key: digest(path) for key, path in profiles})
    lock.update({key: digest(path) for key, path, _ in sources})
    cache_id = hashlib.sha256(json.dumps(lock, sort_keys=True).encode()).hexdigest()[:16]
    return lock, cache_id


def overlay_files(source, system):
    profiles, _ = core_inputs(system)
    return exact_overlays(source, [profile for _, profile in profiles])


def apply_private_core(source, system, files=None):
    # Production builds and offline regression fixtures use this exact path.
    # The caller owns a writable private copy of the checked upstream module.
    if files is None:
        files = overlay_files(source, system)
    _, sources = core_inputs(system)
    for _, path, dest in sources:
        (source / dest).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, source / dest)
    for name, text in files.items():
        (source / name).write_bytes(text.encode("utf-8"))


def download_module(go, env, lock, cwd):
    """Resolve the exact checked Go module and retain its real failure diagnostics."""
    result = subprocess.run([str(go), "mod", "download", "-json", "tailscale.com@v" + lock["version"]],
                            cwd=cwd, env=env, capture_output=True, text=True, errors="replace")
    if result.returncode:
        raise RuntimeError(result.stdout.strip() or result.stderr.strip() or "Tailscale module download failed")
    meta = json.loads(result.stdout)
    if meta.get("Version") != "v" + lock["version"] or meta.get("Sum") != lock["moduleSum"]:
        raise ValueError("Tailscale module checksum/version mismatch")
    return Path(meta["Dir"])


def online_module_env():
    return dict(os.environ, GOWORK="off", GOFLAGS="", GOTOOLCHAIN="local", GOSUMDB="sum.golang.org",
                GONOSUMDB="", GOPRIVATE="", GONOPROXY="none")


def warm_core_cache():
    """Explicit online stage before immutable, offline native fixtures."""
    lock = json.loads(LOCK.read_text("utf-8")); go = go_tool(); env = online_module_env()
    with tempfile.TemporaryDirectory(prefix="tailnova-core-cache-") as tmp:
        root = Path(tmp)
        source = download_module(go,env,lock,root)
        # Verify the downloaded module as a dependency, not as the main module.
        subprocess.run([str(go),"mod","init","tailnova.local/verify-cache"],cwd=root,env=env,check=True)
        subprocess.run([str(go),"mod","edit","-require=tailscale.com@v"+lock["version"]],cwd=root,env=env,check=True)
        subprocess.run([str(go),"mod","download","tailscale.com"],cwd=root,env=env,check=True)
        subprocess.run([str(go),"mod","verify"],cwd=root,env=env,check=True)
        # Fetch the pinned go.mod/go.sum dependency graph in a private writable
        # copy. The following native fixtures intentionally disable the proxy.
        stage=root/"source"; writable_module_copy(source,stage)
        subprocess.run([str(go),"mod","download","all"],cwd=stage,env=env,check=True)
        subprocess.run([str(go),"mod","verify"],cwd=stage,env=env,check=True)
        print(f"PASS checksum-verified Tailscale v{lock['version']} cache and dependencies")


def prepare(system, arch):
    if (system, arch) not in {("windows","amd64"),("windows","arm64"),("linux","amd64"),("linux","arm64")}:
        raise ValueError("Unsupported desktop core target")
    lock, cache_id = cache_identity(system)
    version = lock["version"]
    seed = CACHE / cache_id / (system + "-" + arch)
    if seed.exists():
        verify(seed, system, arch, lock)
        return seed
    seed.parent.mkdir(parents=True, exist_ok=True)
    go = go_tool()
    env = online_module_env()
    with tempfile.TemporaryDirectory(dir=seed.parent) as tmp:
        stage = Path(tmp) / "core"
        stage.mkdir()
        src = download_module(go, env, lock, tmp)
        env.update(GOOS=system, GOARCH=arch, CGO_ENABLED="0")
        flags = f"-s -w -X tailscale.com/version.shortStamp={version} -X tailscale.com/version.longStamp={version}-TailNova-ABI1"
        # Copy the checksum-verified module into a private build tree; Go
        # deliberately disallows overlays that replace files in GOMODCACHE.
        # Source drift is fatal.
        build_src = Path(tmp) / "src"
        writable_module_copy(src, build_src)
        src = build_src
        apply_private_core(src, system)
        extra = ["-tags", lock[system+"BuildTags"]]
        subprocess.run([go, "build", *extra, "-mod=readonly", "-trimpath", "-buildvcs=false",
                        "-ldflags", flags, "-o", str(stage) + os.sep,
                        "./cmd/tailscale", "./cmd/tailscaled"], cwd=src, env=env, check=True)
        shutil.copyfile(src / "LICENSE", stage / "LICENSE")
        shutil.copyfile(src / "licenses" / ("windows.md" if system == "windows" else "tailscale.md"), stage / "THIRD-PARTY.md")
        if system == "windows":
            v = lock["wintunVersion"]
            if not re.fullmatch(r"[0-9.]+", v):
                raise ValueError("Invalid Wintun version")
            upstream = (src / "tsconst/wintun/wintun.go").read_text("utf-8")
            if f'Version = "{v}"' not in upstream or f'SHA256 = "{lock["wintunZipSHA256"]}"' not in upstream:
                raise ValueError("Wintun pin differs from upstream Tailscale")
            archive = Path(tmp) / "wintun.zip"
            with urllib.request.urlopen(f"https://www.wintun.net/builds/wintun-{v}.zip", timeout=90) as resp, archive.open("wb") as out:
                shutil.copyfileobj(resp, out)
            if digest(archive) != lock["wintunZipSHA256"]:
                raise ValueError("Wintun checksum mismatch")
            with zipfile.ZipFile(archive) as z:
                for member, dest in [(f"wintun/bin/{arch}/wintun.dll","wintun.dll"), ("wintun/LICENSE.txt","WINTUN-LICENSE.txt")]:
                    (stage / dest).write_bytes(z.read(member))
        manifest = {"protocol":CORE_PROTOCOL,"revision":CORE_REVISION,"lock":lock, "target":[system,arch], "sha256":{n:digest(stage/n) for n in names(system)}}
        (stage / "seed.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        verify_architecture(stage, system, arch)
        stage.rename(seed)
    return seed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("system", choices=["windows", "linux"])
    parser.add_argument("arch", choices=["amd64", "arm64"])
    args = parser.parse_args()
    print(prepare(args.system, args.arch))
