"""Build TailNova APK, Android modules and the Windows/Linux desktop apps.

Run `python tools/package.py --help`.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "dist"
BUILD = ROOT / "build"
ANDROID = ROOT / "android"
MODULE = ANDROID / "module"
APP = ANDROID / "app"
SRC = APP / "src/main"
IS_WINDOWS = sys.platform == "win32"
EXE = ".exe" if IS_WINDOWS else ""


def require(path):
    if not path.is_file() or not path.stat().st_size:
        raise FileNotFoundError(f"缺少构建依赖: {path}")
    return path


def tool(name, *candidates):
    for path in candidates:
        if path.is_file():
            return path
    found = shutil.which(name)
    if not found:
        raise FileNotFoundError(f"找不到 {name}，请检查本地 build 目录或 PATH")
    return Path(found)


def git_shell():
    if not IS_WINDOWS:
        return tool("sh")
    git = shutil.which("git")
    roots = list(Path(git).resolve().parents)[:3] if git else []
    return tool("sh", *(root / "bin/sh.exe" for root in roots))


def run(*args, cwd=ROOT, env=None, capture=False, data=None):
    result = subprocess.run(list(map(str, args)), cwd=cwd, env=env, input=data,
                            stdout=subprocess.PIPE if capture else None, check=True)
    if capture:
        return result.stdout.decode("utf-8", "replace")


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest() if hasattr(hashlib, "file_digest") else hashlib.sha256(f.read()).hexdigest()


def version_info():
    props = dict(s.split("=", 1) for s in (MODULE / "module.prop").read_text("utf-8-sig").splitlines()
                 if "=" in s and not s.startswith("#"))
    version, code = props["version"].strip(), props["versionCode"].strip()
    if not re.fullmatch(r"\d+(?:\.\d+){1,3}(?:[-+][\w.-]+)?", version):
        raise ValueError("module.prop 的 version 格式不正确")
    if not code.isdecimal() or not 0 < int(code) <= 2100000000:
        raise ValueError("module.prop 的 versionCode 格式不正确")
    return version, code


def argfile(work, name, files, *, quote=True):
    # Keep javac and D8 below Windows command-line length limits.
    lines = [f'"{p.as_posix()}"' if quote else p.as_posix() for p in sorted(files)]
    (work / name).write_bytes(("\n".join(lines) + "\n").encode())
    return "@" + name


def build_apk(work, version, code):
    print("构建并签名 TailNova APK", flush=True)
    default_sdk = BUILD if IS_WINDOWS else Path.home() / "Android/Sdk"
    sdk = Path(os.getenv("ANDROID_SDK_ROOT") or os.getenv("ANDROID_HOME") or default_sdk)
    bt = BUILD / "android-14"
    if not (bt / f"aapt2{EXE}").is_file():
        bt = sdk / "build-tools/34.0.0"
    jar = BUILD / "android-34/android.jar"
    if not jar.is_file():
        jar = sdk / "platforms/android-34/android.jar"
    require(jar)

    ks_pass = os.getenv("TAILNOVA_KS_PASS") or "tailnova"
    key_env = os.getenv("TAILNOVA_KEYSTORE")
    key = Path(key_env).resolve() if key_env else APP / "keystore/tailnova.jks"
    if key_env:
        require(key)
    elif not key.is_file():
        print("生成 TailNova 签名密钥", flush=True)
        key.parent.mkdir(parents=True, exist_ok=True)
        run(tool("keytool"), "-genkeypair", "-keystore", key, "-storepass", ks_pass,
            "-keypass", ks_pass, "-alias", "tailnova", "-keyalg", "RSA",
            "-keysize", "2048", "-validity", "10950",
            "-dname", "CN=TailNova, OU=Community, O=aisyle5, C=IN")

    java, javac = tool("java"), tool("javac")
    manifest = (SRC / "AndroidManifest.xml").read_text("utf-8-sig")
    for field, value in (("versionName", version), ("versionCode", code)):
        manifest, n = re.subn(fr'android:{field}="[^"]*"', fr'android:{field}="{value}"', manifest)
        if n != 1:
            raise ValueError(f"Manifest 中 {field} 字段不唯一")
    (work / "AndroidManifest.xml").write_bytes(manifest.encode())
    aapt2 = require(bt / f"aapt2{EXE}")
    run(aapt2, "compile", "--dir", SRC / "res", "-o", "res.zip", cwd=work)
    run(aapt2, "link", "-o", "base.apk", "-I", jar, "--manifest", "AndroidManifest.xml",
        "--min-sdk-version", "26", "--target-sdk-version", "34", "-R", "res.zip",
        "--java", "gen", "--auto-add-overlay", cwd=work)
    shared = list((APP / "src/shared/java").rglob("*.java"))
    for folder, roots in (("dex", (SRC / "java", work / "gen")),
                          ("module-dex", (APP / "src/module/java",))):
        sources = shared + [file for root in roots for file in root.rglob("*.java")]
        output = work / (folder + "-classes")
        run(javac, "-parameters", "-encoding", "UTF-8", "--release", "11", "-classpath", jar,
            "-d", output, argfile(work, folder + "-sources.txt", sources), cwd=work)
        classes = output.rglob("*.class")
        (work / folder).mkdir()
        shrink = folder == "dex" and os.getenv("TAILNOVA_R8", "1") == "1"
        compiler = "R8" if shrink else "D8"
        options = ["--pg-conf", APP / "r8.pro", "--pg-map-output", work / "mapping.txt"] if shrink else []
        run(java, "-cp", require(bt / "lib/d8.jar"), "com.android.tools.r8." + compiler, *options,
            "--release", "--min-api", "26", "--lib", jar, "--output", folder,
            argfile(work, folder + "-classes.txt", classes, quote=False), cwd=work)
        require(work / folder / "classes.dex")
    with zipfile.ZipFile(work / "base.apk", "a", zipfile.ZIP_DEFLATED) as z:
        require(work / "dex/classes.dex")
        for dex in sorted((work / "dex").glob("classes*.dex")):
            z.write(dex, dex.name)
    align = require(bt / f"zipalign{EXE}")
    run(align, "-p", "4", "base.apk", "aligned.apk", cwd=work)
    apk = work / f"TailNova-{version}.apk"
    sign = [java, "-jar", require(bt / "lib/apksigner.jar")]
    env = dict(os.environ)
    env["TAILNOVA_KS_PASS"] = ks_pass
    run(*sign, "sign", "--ks", key, "--ks-pass", "env:TAILNOVA_KS_PASS",
        "--key-pass", "env:TAILNOVA_KS_PASS", "--ks-key-alias", "tailnova",
        "--min-sdk-version", "26", "--out", apk, "aligned.apk", cwd=work, env=env)
    run(*sign, "verify", "--print-certs", apk, cwd=work)
    run(align, "-c", "4", apk, cwd=work)
    meta = run(require(bt / f"aapt{EXE}"), "dump", "badging", apk, capture=True)
    if f"versionCode='{int(code)}' versionName='{version}'" not in meta:
        raise ValueError("APK 与 module.prop 的版本不一致")
    return apk


def arm64(path):
    data = require(path).read_bytes()
    if data[:6] != b"\x7fELF\x02\x01" or data[18:20] != b"\xb7\x00":
        raise ValueError(f"不是 Linux ARM64 可执行文件: {path}")
    return data


def build_modules(work, version, apk):
    print("编译 tn-guard 并打包 ARM64 模块", flush=True)
    guard = work / "tn-guard-arm64"
    ndk = Path(os.environ.get("ANDROID_NDK_HOME") or BUILD / "android-ndk-r27d")
    if IS_WINDOWS:
        ndk_host = "windows-x86_64"
    elif sys.platform.startswith("linux"):
        ndk_host = "linux-x86_64"
    else:
        raise ValueError("模块打包仅支持 Windows 和 Linux")
    clang = require(ndk / "toolchains/llvm/prebuilt" / ndk_host / "bin" / f"clang++{EXE}")
    run(clang, "--target=aarch64-linux-android26", "-std=c++20", "-Oz", "-Wall", "-Werror",
        "-fno-exceptions", "-fno-rtti", "-nostdlib++", "-Wl,-z,max-page-size=16384", "-s",
        ANDROID / "guard/guard.cpp", "-o", guard)
    files = (ROOT / "tools/module-files.txt").read_text("utf-8").splitlines()
    sh = git_shell()
    contents = {"LICENSE": require(ROOT / "LICENSE").read_text("utf-8-sig").encode()}
    for name in files:
        data = require(MODULE / name).read_text("utf-8-sig").encode()
        if data.startswith(b"#!") or name.startswith("tailscale/scripts/"):
            run(sh, "-n", data=data)
        contents[name] = data
    contents["app/TailNova.apk"] = apk.read_bytes()
    contents["tailscale/clipboard/bridge.dex"] = require(work / "module-dex/classes.dex").read_bytes()
    contents["tailscale/bin/tn-guard-arm64"] = arm64(guard)
    modules = []
    for full in (False, True):
        if full:
            source = Path(os.getenv("TS_ANDROID_CORE") or BUILD / "seed-bin/tailscaled-arm64")
            contents["tailscale/bin/tailscaled-arm64"] = arm64(source)
            if b"TailNova-ABI-4" not in contents["tailscale/bin/tailscaled-arm64"]:
                raise ValueError("需要定制核心 ABI 4，请设置 TS_ANDROID_CORE")
        path = work / ("TailNova-" + version + ("-full" if full else "") + ".zip")
        with zipfile.ZipFile(path, "w") as z:
            for name, data in contents.items():
                info = zipfile.ZipInfo(name)
                info.create_system = 3
                exe = name.startswith(("tailscale/scripts/", "tailscale/bin/")) or data.startswith(b"#!")
                info.external_attr = (0o100755 if exe else 0o100644) << 16
                z.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
        with zipfile.ZipFile(path) as z:
            if z.testzip() or set(z.namelist()) != set(contents) or z.read("app/TailNova.apk") != contents["app/TailNova.apk"]:
                raise ValueError(f"模块校验失败: {path.name}")
        modules.append(path)
    return modules


def build_windows(work, version, arch="amd64"):
    if not IS_WINDOWS:
        raise ValueError("Windows 桌面端只能在 Windows 上构建")
    print(f"构建 Windows {arch} 桌面端", flush=True)
    script = require(ROOT / "desktop/windows/build.ps1")
    run(tool("pwsh"), "-NoProfile", "-File", script,"-Arch",arch)
    exe = require(BUILD / ("native-arm64" if arch=="arm64" else "native") / "TailNova.exe")
    from desktop_core import prepare, verify_windows_pe
    verify_windows_pe(exe,arch)
    seed = prepare("windows", arch)
    from desktop_updater import prepare as build_updater
    updater = build_updater("windows", arch)
    verify_windows_pe(updater,arch)
    product = work / f"TailNova-{version}-{arch}.exe"
    run(tool("makensis"), "/V2", f"/DTARGET_ARCH={arch}", f"/DGUI={exe}", f"/DSEED={seed}", f"/DUPDATER={updater}",
        f"/DOUTPUT={product}", f"/DVERSION={version}", ROOT / "desktop/windows/installer.nsi")
    require(product)
    return product


def build_linux(work, version, arch):
    if not sys.platform.startswith("linux"):
        raise ValueError("Linux 桌面端只能在 Linux 上构建")
    print("构建 Linux 桌面端与 deb 安装包", flush=True)
    run(tool("bash"), require(ROOT / "desktop/linux/build.sh"), "--arch", arch)
    run(tool("bash"), require(ROOT / "desktop/linux/package.sh"), work, version, arch)
    product = require(work / f"TailNova-{version}-{arch}.deb")
    with product.open("rb") as handle:
        if handle.read(8) != b"!<arch>\n":
            raise ValueError("Linux 安装包格式错误")
    return product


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
