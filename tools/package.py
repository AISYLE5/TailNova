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

from tools.android.package import build_apk, build_modules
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


def main():
    parser = argparse.ArgumentParser(description="构建 TailNova APK、Android 模块和 Windows/Linux 桌面端。")
    parser.add_argument("target", choices=["all", "android", "apk", "windows", "linux"], nargs="?", default="all",
                        help="all 当前平台全部 / android APK 和两种模块 / apk 仅应用 / windows Windows 桌面端 / linux Linux 桌面端（仅 Linux）")
    parser.add_argument("--subdir", help="在 dist 下使用独立输出目录")
    parser.add_argument("--arch",choices=["amd64","arm64","all"],help="桌面端目标架构：默认本机；all 同时生成 amd64 和 arm64")
    args = parser.parse_args()
    desktop_host = "windows" if IS_WINDOWS else "linux" if sys.platform.startswith("linux") else None
    if args.arch and (not desktop_host or args.target not in ("all", desktop_host)):
        parser.error("--arch requires a desktop packaging target on the appropriate host")
    native = (os.environ.get("PROCESSOR_ARCHITEW6432") or os.environ.get("PROCESSOR_ARCHITECTURE","AMD64")
              if IS_WINDOWS else os.uname().machine)
    arch = args.arch or ("arm64" if native.lower() in ("arm64","aarch64") else "amd64")
    if args.target == "windows" and not IS_WINDOWS:
        parser.error("windows 目标仅支持 Windows")
    if args.target == "linux" and not sys.platform.startswith("linux"):
        parser.error("linux 目标仅支持 Linux")
    if args.subdir is not None and not re.fullmatch(r"[a-zA-Z0-9_-]+", args.subdir):
        parser.error("输出子目录仅允许字母、数字、下划线和连字符")
    version, code = version_info()
    BUILD.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="package-", dir=BUILD))
    print(f"版本 {version} ({code})  目标 {args.target}\n工作目录 {work}", flush=True)
    products = []
    if args.target not in ("windows", "linux"):
        apk = build_apk(work, version, code)
        products.append(apk)
        if args.target != "apk":
            products.extend(build_modules(work, version, apk))
    if args.target == "windows" or (args.target == "all" and IS_WINDOWS):
        for target_arch in (("amd64","arm64") if arch=="all" else (arch,)):
            products.append(build_windows(work, version,target_arch))
    if args.target == "linux" or (args.target == "all" and sys.platform.startswith("linux")):
        for target_arch in (("amd64","arm64") if arch=="all" else (arch,)):
            products.append(build_linux(work, version, target_arch))
    publish(work, products, version, args.target+("-"+arch if args.target in ("windows","linux") and arch!="amd64" else ""), DIST / (args.subdir or ""))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError, zipfile.BadZipFile) as exc:
        print(f"打包失败: {exc}", file=sys.stderr)
        sys.exit(1)
