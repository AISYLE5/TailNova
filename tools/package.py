"""Build TailNova APK, Android modules and Windows/Linux desktop apps.

Run `python tools/package.py --help`.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

# Keep the public script usable from any working directory.
if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from tools.android.package import build_apk, build_modules, read_module_core
from tools.build_support import BUILD, IS_WINDOWS, ROOT, digest, version_tuple
from tools.desktop.package import build_linux, build_windows

DIST = ROOT / "dist"


def version_info():
    props = dict(s.split("=", 1) for s in (ROOT / "android/module/module.prop").read_text("utf-8-sig").splitlines()
                 if "=" in s and not s.startswith("#"))
    version, code = props["version"].strip(), props["versionCode"].strip()
    validate_app_version(version)
    if not code.isdecimal() or not 0 < int(code) <= 2100000000:
        raise ValueError("module.prop 的 versionCode 格式不正确")
    return version, code


def validate_app_version(version):
    try:
        parts = version_tuple(version)
        if any(part > 65535 for part in parts):
            raise ValueError("Windows VERSIONINFO component exceeds 16 bits")
    except ValueError as exc:
        raise ValueError("module.prop 的 version 必须为稳定 x.y.z，且每段不超过 65535") from exc


def product_groups(version):
    validate_app_version(version)
    stem = f"TailNova-{version}"
    return {
        "android": [f"{stem}.apk", f"{stem}.zip", f"{stem}-full.zip"],
        "windows": [f"{stem}-{arch}.exe" for arch in ("amd64", "arm64")],
        "linux": [f"{stem}-{arch}.deb" for arch in ("amd64", "arm64")],
    }


def publish(work, products, version, target, dest_dir=DIST):
    dest_dir.mkdir(parents=True, exist_ok=True)
    history = dest_dir / "_history" / work.name

    def replace_product(p):
        dest = dest_dir / p.name
        if dest.exists():
            if digest(dest) == digest(p):
                print(f"已是最新  {dest}")
                return
            history.mkdir(parents=True, exist_ok=True)
            shutil.copy2(dest, history / p.name)
        # Staging and dist share one filesystem. Never write a partial output.
        try:
            os.replace(p, dest)
        except PermissionError:
            # A running receiver keeps its image mapped. Keep the old receiver
            # running from history, and restore it if the replacement fails.
            if not dest.exists():
                raise
            backup = history / p.name
            os.replace(dest, backup)
            try:
                os.replace(p, dest)
            except OSError:
                os.replace(backup, dest)
                raise
            print(f"旧版仍在运行，已移至  {backup}")
        print(f"已生成    {dest}")

    groups = product_groups(version)
    expected=set(sum(groups.values(),[]))
    if len({p.name for p in products})!=len(products) or not all(p.name in expected for p in products):
        raise ValueError("Unexpected package product name")
    for p in products:
        replace_product(p)

    # Reconcile the manifests against actual current-version files in dist
    # after every successful target build, not merely this invocation's
    # products. A later Linux/Windows/APK-only build must not leave aggregate
    # or platform checksum files referring to replaced binaries.
    hashes={name:digest(dest_dir / name) for group in groups.values() for name in group
            if (dest_dir / name).is_file()}
    manifests={**groups,"":sum(groups.values(),[])}
    if target=="apk" or (dest_dir / f"SHA256SUMS-{version}-apk.txt").exists():
        manifests["apk"]=groups["android"][:1]
    for group,names in manifests.items():
        lines=[f"{hashes[name]}  {name}\n" for name in names if name in hashes]
        if not lines:
            continue
        suffix=f"-{group}" if group else ""
        sums=work / f"SHA256SUMS-{version}{suffix}.txt"
        sums.write_bytes("".join(lines).encode("ascii"))
        replace_product(sums)
    if history.exists():
        print(f"旧版备份  {history}")


def main(argv=None):
    desktop_host = "windows" if IS_WINDOWS else "linux" if sys.platform.startswith("linux") else None
    targets = ["all", "android", "apk"]
    if desktop_host:
        targets.append(desktop_host)
    parser = argparse.ArgumentParser(description="构建 TailNova 安装包；桌面目标同时构建 amd64 和 arm64。")
    parser.add_argument("target", choices=targets, nargs="?", default="all",
                        help="all：全部；android：APK 和两种模块；apk：仅 APK；本机桌面目标：两种架构的安装包")
    target = parser.parse_args(argv).target
    version, code = version_info()
    staging = (BUILD / "work/packages").resolve()
    staging.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix=f"{target}-", dir=staging))
    print(f"版本 {version} ({code})  目标 {target}\n构建目录 {work}", flush=True)
    products = []
    core = read_module_core() if target in ("all", "android") else None
    if target in ("all", "android", "apk"):
        apk = build_apk(work, version, code)
        products.append(apk)
        if core is not None:
            products.extend(build_modules(work, version, apk, core))
            del core
    if desktop_host and target in ("all", desktop_host):
        build_desktop = build_windows if desktop_host == "windows" else build_linux
        for arch in ("amd64", "arm64"):
            products.append(build_desktop(work, version, arch))
    publish(work, products, version, target, DIST)
    # Only clean this invocation's private staging directory after publication.
    # Failed runs stay available at the path printed above.
    if work.resolve() == work and work.parent == staging:
        try:
            shutil.rmtree(work)
        except OSError as exc:
            print(f"产物已生成；未能清理临时目录 {work}: {exc}", file=sys.stderr)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError, zipfile.BadZipFile) as exc:
        print(f"打包失败: {exc}", file=sys.stderr)
        sys.exit(1)
