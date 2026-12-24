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

ROOT = Path(__file__).resolve().parents[2]
LOCK = ROOT / "feeds/desktop-core.json"
CACHE = ROOT / "build/seed-bin/desktop"


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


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
    if (meta.get("lock") != lock or meta.get("target") != [system, arch]
            or set(meta.get("sha256", {})) != set(expected)
            or any(digest(seed / name) != meta["sha256"][name] for name in expected)):
        raise ValueError(f"Invalid desktop seed: {seed}")
    # Reject wrong-architecture executables, even if a local seed was mislabeled.
    for name in expected[:2] + (["wintun.dll"] if system == "windows" else []):
        with (seed / name).open("rb") as fp:
            head = fp.read(64)
            if system == "windows":
                verify_windows_pe(seed / name, arch)
            elif head[:6] != b"\x7fELF\x02\x01" or int.from_bytes(head[18:20], "little") != {"amd64":62, "arm64":183}[arch]:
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


def cache_identity(system):
    if system not in {"windows","linux"}:
        raise ValueError("Unsupported desktop core system")
    lock = json.loads(LOCK.read_text("utf-8"))
    version = lock["version"]
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise ValueError("Invalid desktop core version")
    # Address the cache by the whole lock, not just the Tailscale version.
    overlay = ROOT / "desktop" / system / "core-overlay.json"
    cli_overlay = ROOT / "feeds/desktop-cli-overlay.json"
    bypass_overlay = ROOT / "feeds/desktop-bypass-overlay.json"
    bypass_src = ROOT / "desktop/common/core-bypass.go"
    bypass_router_src = ROOT / "desktop/common/core-bypass-router.go"
    account_src = ROOT / "desktop/common/accountflow.go"
    lock = dict(lock, accountFlowSHA256=digest(account_src), cliOverlaySHA256=digest(cli_overlay), **{system+"OverlaySHA256":digest(overlay), system+"BuildTags":"ts_omit_clientupdate"})
    lock.update(bypassOverlaySHA256=digest(bypass_overlay), bypassSHA256=digest(bypass_src), bypassRouterSHA256=digest(bypass_router_src))
    priority_src = ROOT / "desktop/windows/core-priority.go"
    if system == "windows":
        lock["prioritySHA256"] = digest(priority_src)
        lock["driveSHA256"] = digest(ROOT / "desktop/windows/core-drive.go")
    cache_id = hashlib.sha256(json.dumps(lock, sort_keys=True).encode()).hexdigest()[:16]
    return lock, cache_id


def prepare(system, arch):
    if (system, arch) not in {("windows","amd64"),("windows","arm64"),("linux","amd64"),("linux","arm64")}:
        raise ValueError("Unsupported desktop core target")
    lock, cache_id = cache_identity(system)
    version = lock["version"]
    overlay = ROOT / "desktop" / system / "core-overlay.json"
    cli_overlay = ROOT / "feeds/desktop-cli-overlay.json"
    bypass_overlay = ROOT / "feeds/desktop-bypass-overlay.json"
    bypass_src = ROOT / "desktop/common/core-bypass.go"
    bypass_router_src = ROOT / "desktop/common/core-bypass-router.go"
    account_src = ROOT / "desktop/common/accountflow.go"
    priority_src = ROOT / "desktop/windows/core-priority.go"
    seed = CACHE / cache_id / (system + "-" + arch)
    if seed.exists():
        verify(seed, system, arch, lock)
        return seed
    seed.parent.mkdir(parents=True, exist_ok=True)
    go = shutil.which("go") or ROOT / ("build/toolchain/go/bin/go.exe" if os.name == "nt" else "build/toolchain/go/bin/go")
    env = dict(os.environ, GOWORK="off", GOFLAGS="", GOTOOLCHAIN="local")
    with tempfile.TemporaryDirectory(dir=seed.parent) as tmp:
        stage = Path(tmp) / "core"
        stage.mkdir()
        meta = json.loads(subprocess.check_output(
            [go, "mod", "download", "-json", "tailscale.com@v" + version], cwd=tmp, env=env))
        if meta["Version"] != "v" + version or meta["Sum"] != lock["moduleSum"]:
            raise ValueError("Tailscale module checksum/version mismatch")
        src = Path(meta["Dir"])
        env.update(GOOS=system, GOARCH=arch, CGO_ENABLED="0")
        flags = f"-s -w -X tailscale.com/version.shortStamp={version} -X tailscale.com/version.longStamp={version}-TailNova"
        # Copy the checksum-verified module into a private build tree; Go
        # deliberately disallows overlays that replace files in GOMODCACHE.
        # Source drift is fatal, never a fallback to the official endpoint.
        build_src = Path(tmp) / "src"
        writable_module_copy(src, build_src)
        src = build_src
        shutil.copyfile(account_src, src / "cmd/tailscale/cli/tailnova_account.go")
        shutil.copyfile(bypass_src, src / "ipn/ipnlocal/tailnova_bypass.go")
        shutil.copyfile(bypass_router_src, src / "wgengine/router/tailnova_bypass.go")
        if system == "windows":
            shutil.copyfile(priority_src, src / "cmd/tailscaled/tailnova_priority_windows.go")
            shutil.copyfile(ROOT / "desktop/windows/core-drive.go", src / "cmd/tailscaled/tailnova_drive_windows.go")
        for profile in (overlay, cli_overlay, bypass_overlay):
            for name, edits in json.loads(profile.read_text("utf-8")).items():
                orig = src / name
                data = orig.read_text("utf-8")
                for old, new, count in edits:
                    if data.count(old) != count:
                        raise ValueError(f"Review desktop core overlay after upstream update: {name}")
                    data = data.replace(old, new)
                orig.write_bytes(data.encode("utf-8"))  # read_text already normalized source newlines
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
        manifest = {"lock":lock, "target":[system,arch], "sha256":{n:digest(stage/n) for n in names(system)}}
        (stage / "seed.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        verify(stage, system, arch, lock)
        stage.rename(seed)
    return seed


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("system", choices=["windows", "linux"])
    parser.add_argument("arch", choices=["amd64", "arm64"])
    args = parser.parse_args()
    print(prepare(args.system, args.arch))
