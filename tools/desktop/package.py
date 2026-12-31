"""Build Windows and Linux desktop installers."""
import sys

from ..build_support import BUILD, IS_WINDOWS, ROOT, require, run, tool
from .core import prepare, verify_windows_pe
from .updater import prepare as build_updater


def build_windows(work, version, arch="amd64"):
    if not IS_WINDOWS:
        raise ValueError("Windows 桌面端只能在 Windows 上构建")
    print(f"构建 Windows {arch} 桌面端", flush=True)
    script = require(ROOT / "desktop/windows/build.ps1")
    run(tool("pwsh"), "-NoProfile", "-File", script,"-Arch",arch)
    exe = require(BUILD / ("native-arm64" if arch=="arm64" else "native") / "TailNova.exe")
    verify_windows_pe(exe,arch)
    seed = prepare("windows", arch)
    updater = build_updater("windows", arch)
    verify_windows_pe(updater,arch)
    product = work / f"TailNova-{version}-{arch}.exe"
    run(tool("makensis"), "/V2", f"/DTARGET_ARCH={arch}", f"/DGUI={exe}", f"/DSEED={seed}", f"/DUPDATER={updater}",
        f"/DOUTPUT={product}", f"/DVERSION={version}", ROOT / "desktop/windows/package.nsi")
    require(product)
    return product


def build_linux(work, version, arch):
    if not sys.platform.startswith("linux"):
        raise ValueError("Linux 桌面端只能在 Linux 上构建")
    print(f"构建 Linux {arch} 桌面端与 DEB 安装包", flush=True)
    run(tool("bash"), require(ROOT / "desktop/linux/build.sh"), "--arch", arch)
    run(tool("bash"), require(ROOT / "desktop/linux/package.sh"), work, version, arch)
    product = require(work / f"TailNova-{version}-{arch}.deb")
    with product.open("rb") as handle:
        if handle.read(8) != b"!<arch>\n":
            raise ValueError("Linux 安装包格式错误")
    return product
