"""Prepare or verify local assets. Only check --online reads GitHub. Never publishes."""
import argparse
import json
import lzma
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
from zipfile import ZipFile, BadZipFile

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from tools import core_release, core_sign, install_manifest
from tools.android import package as android
from tools.android.core import feed
from tools.build_support import ROOT, IS_WINDOWS, digest, tool
from tools.desktop import release as desktop
from tools.package import DIST, product_groups, version_info

REPO = desktop.REPO
CORE = DIST / "core"
FEEDS = DIST / "feeds"


def windows_updater(data):
    # package.nsi uses NSIS solid LZMA. Each expanded record is length-prefixed.
    start = data.index(b"\xef\xbe\xad\xdeNullsoftInst") + 24
    props = data[start:start+5]
    if props != b"\x5d\x00\x00\x80\x00":
        raise ValueError("Unexpected NSIS compression settings")
    decoder = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=[
        dict(id=lzma.FILTER_LZMA1, dict_size=8 << 20, lc=3, lp=0, pb=2)])
    limit = 192 << 20
    payload = decoder.decompress(data[start+5:], max_length=limit)
    if len(payload) == limit:
        raise ValueError("NSIS payload exceeds release limit")
    pos = 0
    matches = []
    while pos < len(payload):
        length = int.from_bytes(payload[pos:pos+4], "little")
        pos += 4
        if pos + length > len(payload):
            raise ValueError("Truncated NSIS record")
        if payload.startswith(b"MZ", pos) and payload.find(b"/main/feeds/desktop-core-update.json", pos, pos+length) >= 0:
            matches.append(payload[pos:pos+length])
        pos += length
    if len(matches) != 1:
        raise ValueError("Expected one embedded Windows core updater")
    return matches[0]


def linux_updater(path):
    if IS_WINDOWS:
        archive = subprocess.check_output(["tar", "-xOf", path, "data.tar.zst"])
    else:
        archive = subprocess.check_output(["dpkg-deb", "--fsys-tarfile", path])
    return subprocess.check_output(["tar", "-xOf", "-", "./usr/lib/tailnova/tailnova-update"], input=archive)


def check_updater(data, system, arch, key):
    if system == "windows":
        off = int.from_bytes(data[60:64], "little")
        valid = (data.startswith(b"MZ") and data[off:off+4] == b"PE\0\0" and
                 int.from_bytes(data[off+4:off+6], "little") == {"amd64": 0x8664, "arm64": 0xaa64}[arch])
    else:
        valid = (data.startswith(b"\x7fELF\x02\x01") and
                 int.from_bytes(data[18:20], "little") == {"amd64": 62, "arm64": 183}[arch])
    if not valid or b"/main/feeds/desktop-core-update.json" not in data or not key or key.encode() not in data:
        raise ValueError(f"{system}-{arch}: wrong updater architecture, channel or release public key")


def check_installers(directory, version):
    current, code = version_info()
    if version != current:
        raise ValueError("Installer version differs from module.prop")
    identity = core_sign.release_identity()
    key = identity["publicKey"]
    groups = product_groups(version)
    apk, slim, full = [directory / name for name in groups["android"]]
    subprocess.run([sys.executable, ROOT/"tests/packaging/test.py", "artifacts", "--dist", directory], check=True)
    subprocess.run([sys.executable, ROOT/"tests/android/check_package.py", slim, full, apk], check=True)
    java = tool("java")
    bt, _ = android.build_tools()
    sign = [java, *android.signer_java_options(java), "-jar", bt/"lib/apksigner.jar"]
    android.verify_apk(apk, version, code, identity["apkCertificateSHA256"], sign, bt)
    for path in (slim, full):
        with ZipFile(path) as z:
            if z.read("module.prop").splitlines() != (android.MODULE/"module.prop").read_bytes().splitlines():
                raise ValueError(f"{path.name}: module.prop mismatch")
            for name in ["tn-verify"] + (["tailscaled"] if path == full else []):
                if key.encode() not in z.read(f"tailscale/bin/{name}-arm64"):
                    raise ValueError(f"{path.name}: {name} missing release public key")
    for system, arch in desktop.TARGETS:
        path = next(directory / n for n in groups[system] if f"-{arch}." in n)
        data = windows_updater(path.read_bytes()) if system == "windows" else linux_updater(path)
        check_updater(data, system, arch, key)
    print("PASS pinned APK certificate, module versions, Android verifier/core and four native updaters")


def app_feeds(version, code):
    base = f"https://github.com/{REPO}/releases"
    return {
        "android-module-update.json": dict(version=version, versionCode=int(code),
            zipUrl=f"{base}/download/v{version}/TailNova-{version}-full.zip",
            changelog=f"https://raw.githubusercontent.com/{REPO}/main/README.md"),
        "desktop-app-update.json": dict(schema=1, repo=REPO, status="published", version=version,
            platforms=[desktop.key(*target) for target in desktop.TARGETS]),
    }


def write_json(path, data):
    path.write_bytes((json.dumps(data, indent=2) + "\n").encode("utf-8"))


def prepare(android_dir, desktop_dir):
    if os.getenv("TAILNOVA_RELEASE_BUILD") != "1":
        raise ValueError("Set TAILNOVA_RELEASE_BUILD=1 for release preparation")
    core_sign.public_key(required=True)
    version, code = version_info()
    check_installers(DIST, version)
    subprocess.run([sys.executable, ROOT/"tests/android/check_core.py", android_dir,
                    "--module", DIST/f"TailNova-{version}-full.zip"], check=True)
    meta = feed.release_metadata(feed.read(android_dir/"latest.json"))
    v, rev = meta["version"], desktop.CORE_REVISION
    if v != feed.read(ROOT/"desktop/core-lock.json")["version"]:
        raise ValueError("Android release differs from the reviewed core lock")
    desktop_meta = desktop.archive_metadata(v, rev, desktop_dir)
    CORE.mkdir(exist_ok=True)
    FEEDS.mkdir(exist_ok=True)
    asset = meta["assets"]["arm64"]
    for source, name in [(android_dir/asset, asset), (android_dir/"SHA256SUMS", asset+".sha256"),
                         (android_dir/"LICENSE", asset+".LICENSE"), (android_dir/"latest.json", asset+".json")]:
        shutil.copyfile(source, CORE/name)
    for target in desktop.TARGETS:
        name = desktop.asset(*target, v, rev)
        shutil.copyfile(desktop_dir/name, CORE/name)
    meta.update(repo=REPO, publishedAtEpoch=int(time.time()))
    for platform, data in (("android", meta), ("desktop", desktop_meta)):
        path = FEEDS/f"{platform}-core-update.json"
        write_json(path, data)
        core_sign.sign(path, platform)
    shutil.copyfile(FEEDS/"desktop-core-update.json", CORE/desktop.manifest_asset(v, rev))
    for name, data in app_feeds(version, code).items():
        write_json(FEEDS/name, data)
    check_feeds(version, code)
    install_manifest.create(DIST, version)


def check_feeds(version, code):
    key = core_sign.release_identity()["publicKey"]
    for name, expected in app_feeds(version, code).items():
        if feed.read(FEEDS/name) != expected:
            raise ValueError(f"Incorrect application feed: {name}")
    a = feed.published(FEEDS/"android-core-update.json", REPO)
    if not a or a["repo"] != REPO or a["publishedAtEpoch"] >= 100000000000:
        raise ValueError("Android core channel is not installable")
    core_sign.verify_signature(a, "android", key)
    asset = a["assets"]["arm64"]
    v = feed.read(ROOT/"desktop/core-lock.json")["version"]
    notices = (CORE/(asset+".LICENSE")).read_bytes()
    android.check_notices(notices)
    for suffix in ("", "-full"):
        with ZipFile(DIST/f"TailNova-{version}{suffix}.zip") as module:
            if module.read("LICENSE") != notices:
                raise ValueError("Android notices differ from core")
    if (a["version"] != v or a["revision"] != feed.read(ROOT/"tools/core-revisions.json")["android"]
            or feed.read(CORE/(asset+".json")) != {k:w for k,w in a.items() if k not in ("signature","repo","publishedAtEpoch")}):
        raise ValueError("Android core archive or sidecars differ from the signed feed")
    subprocess.run([sys.executable, ROOT/"tests/android/check_core.py", CORE, "--asset", asset,
                    "--module", DIST/f"TailNova-{version}-full.zip"], check=True)
    d = feed.read(FEEDS/"desktop-core-update.json")
    if not desktop.published_identity(d) or d["version"] != v or d["revision"] != desktop.CORE_REVISION:
        raise ValueError("Desktop core channel is not installable")
    core_sign.verify_signature(d, "desktop", key)
    if (feed.read(CORE/desktop.manifest_asset(v, d["revision"])) != d or
            desktop.archive_metadata(v, d["revision"], CORE) != {k:w for k,w in d.items() if k != "signature"}):
        raise ValueError("Desktop core archives differ from the signed feed")
    print("PASS four local feed candidates and five signed core assets")


def preflight(publishing):
    version = feed.read(ROOT/"desktop/core-lock.json")["version"]
    revisions = feed.read(ROOT/"tools/core-revisions.json")
    for platform in ("android", "desktop"):
        public = feed.read(ROOT/"feeds"/f"{platform}-core-update.json")
        revision = revisions[platform]
        if type(revision) is not int or not 1 <= revision <= 999999:
            raise ValueError(f"Invalid {platform} revision")
        if public.get("status") == "unpublished":
            if publishing:
                raise ValueError(f"Publish {platform} core first")
            continue
        state = feed.compare(version, public, revision)
        if state == "older" or (publishing and state != "same"):
            raise ValueError(f"{platform} core mismatch: expected {version} r{revision}, "
                             f"public {public['version']} r{public['revision']}. Review the lock and revision.")


def check_online():
    """Read-only prerequisite for shipping the slim module after core publication."""
    if os.getenv("GITHUB_ACTIONS") != "true" and not (os.getenv("HTTPS_PROXY") or os.getenv("https_proxy")):
        raise ValueError("Configure HTTPS_PROXY for GitHub CLI")
    tag = json.loads(core_release.gh("api", f"repos/{REPO}/releases/tags/core", capture=True).stdout)
    remote = core_release.get_remote(REPO, tag["id"])
    expected = {}
    for platform in ("android", "desktop"):
        name = f"{platform}-core-update.json"
        response = core_release.gh("api", f"repos/{REPO}/contents/feeds/{name}?ref=main",
                                   "-H", "Accept: application/vnd.github.raw+json", capture=True)
        data = json.loads(response.stdout)
        if data.get("status") == "unpublished":
            raise ValueError(f"{name}: still unpublished on main")
        core_sign.verify_signature(data, platform, core_sign.release_identity()["publicKey"])
        local = feed.read(FEEDS/name)
        # The publication job stamps the Android feed at upload time.
        if platform == "android":
            if type(data.get("publishedAtEpoch")) is not int or not 0 < data["publishedAtEpoch"] < 100000000000:
                raise ValueError("Invalid Android publication time")
            for field in ("publishedAtEpoch", "signature"):
                local[field] = data[field]
            expected[local["assets"]["arm64"]] = {k:local[k] for k in ("size","sha256")}
        else:
            for target in desktop.TARGETS:
                asset = desktop.asset(*target, local["version"], local["revision"])
                expected[asset] = local["assets"][desktop.key(*target)]
        if data != local:
            raise ValueError(f"{name}: public feed differs from the tested release")
    core_release.check_assets(remote, expected, "published")
    print("PASS public core feeds and assets")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("preflight").add_argument("--publishing", action="store_true")
    make = sub.add_parser("prepare")
    make.add_argument("android_dir", type=Path)
    make.add_argument("desktop_dir", type=Path)
    sub.add_parser("check").add_argument("--online", action="store_true", help="also verify GitHub main and core assets")
    args = parser.parse_args()
    version, code = version_info()
    if args.command == "preflight":
        preflight(args.publishing)
        return
    if args.command == "prepare":
        prepare(args.android_dir, args.desktop_dir)
    else:
        check_installers(DIST, version)
        check_feeds(version, code)
    install_manifest.verify(DIST/f"TailNova-{version}-installers.json", core_sign.release_identity()["publicKey"],
                            [DIST/n for n in install_manifest.asset_names(version)])
    print("PASS signed local installer set")
    if args.command == "check" and args.online:
        check_online()
    else:
        print("Offline only: public channels have not been checked")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, BadZipFile, lzma.LZMAError, subprocess.CalledProcessError) as exc:
        sys.exit(f"FAIL release: {exc}")
