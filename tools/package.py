"""Build TailNova APK, Android modules and Windows/Linux desktop apps.

Run `python tools/package.py --help`.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

# Keep the public script usable from any working directory.
if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from tools.android.package import build_apk, build_modules, read_module_core
from tools.build_support import BUILD, IS_WINDOWS, ROOT, digest
from tools.desktop.package import build_linux, build_windows

DIST = ROOT / "dist"


def version_info():
    props = dict(s.split("=", 1) for s in (ROOT / "android/module/module.prop").read_text("utf-8-sig").splitlines()
                 if "=" in s and not s.startswith("#"))
    version, code = props["version"].strip(), props["versionCode"].strip()
    if not re.fullmatch(r"\d+(?:\.\d+){1,3}(?:[-+][\w.-]+)?", version):
        raise ValueError("module.prop 的 version 格式不正确")
    if not code.isdecimal() or not 0 < int(code) <= 2100000000:
        raise ValueError("module.prop 的 versionCode 格式不正确")
    return version, code


def publish(work, products, version, target, dest_dir=DIST):
    dest_dir.mkdir(parents=True, exist_ok=True)
    suffix = "" if target == "all" else "-" + target
    sums = work / f"SHA256SUMS-{version}{suffix}.txt"
    sums.write_bytes("".join(f"{digest(p)}  {p.name}\n" for p in products).encode())
    history = dest_dir / "_history" / work.name
    for p in [*products, sums]:
        dest = dest_dir / p.name
        if dest.exists():
            if digest(dest) == digest(p):
                print(f"已是最新  {dest}")
                continue
            history.mkdir(parents=True, exist_ok=True)
            shutil.copy2(dest, history / p.name)
        # Staging and dist share one filesystem. Never write a partial output.
        try:
            os.replace(p, dest)
        except PermissionError:
            # A running receiver keeps its image mapped. Windows still allows
            # renaming it, so let the old receiver continue from history.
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
