"""Local Windows builds. Run package.cmd or python package.py --help."""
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

ROOT = Path(__file__).resolve().parents[2]
DIST = ROOT / "dist"
BUILD = ROOT / "build"
ANDROID = ROOT / "android"
MODULE = ANDROID / "module"
APP = ANDROID / "app"
SRC = APP / "src/main"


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
    if not re.fullmatch(r"v?\d+(?:\.\d+){1,3}(?:[-+][\w.-]+)?", version):
        raise ValueError("module.prop 的 version 格式不正确")
    if not code.isdecimal() or not 0 < int(code) <= 2100000000:
        raise ValueError("module.prop 的 versionCode 格式不正确")
    return version, code


def argfile(work, name, files, *, quote=True):
    # Keep javac and D8 below Windows command-line length limits.
    # D8 reads raw lines, while javac uses shell-like quoting.
    lines = [f'"{p.as_posix()}"' if quote else p.as_posix() for p in sorted(files)]
    (work / name).write_bytes(("\n".join(lines) + "\n").encode())
    return "@" + name


def build_apk(work, version, code):
    print("构建并签名 TailBridge APK", flush=True)
    sdk = Path(os.getenv("ANDROID_SDK_ROOT") or os.getenv("ANDROID_HOME") or BUILD)
    bt = BUILD / "android-14"
    if not (bt / "aapt2.exe").is_file():
        bt = sdk / "build-tools/34.0.0"
    jar = BUILD / "android-34/android.jar"
    if not jar.is_file():
        jar = sdk / "platforms/android-34/android.jar"
    require(jar)
    key = require(Path(os.getenv("TAILBRIDGE_KEYSTORE") or APP / "keystore/tailbridge.jks").resolve())
    java, javac = tool("java"), tool("javac")
    manifest = (SRC / "AndroidManifest.xml").read_text("utf-8-sig")
    for field, value in (("versionName", version), ("versionCode", code)):
        manifest, n = re.subn(fr'android:{field}="[^"]*"', f'android:{field}="{value}"', manifest)
        if n != 1:
            raise ValueError(f"Manifest 中 {field} 字段不唯一")
    (work / "AndroidManifest.xml").write_bytes(manifest.encode())
    aapt = require(bt / "aapt2.exe")
    run(aapt, "compile", "--dir", SRC / "res", "-o", "res.zip", cwd=work)
    run(aapt, "link", "-o", "base.apk", "-I", jar, "--manifest", "AndroidManifest.xml",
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
        shrink = folder == "dex" and os.getenv("TAILBRIDGE_R8", "1") == "1"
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
    align = require(bt / "zipalign.exe")
    run(align, "-p", "4", "base.apk", "aligned.apk", cwd=work)
    apk = work / f"TailBridge-{version}.apk"
    sign = [java, "-jar", require(bt / "lib/apksigner.jar")]
    env = dict(os.environ)
    env.setdefault("TAILBRIDGE_KS_PASS", "tailbridge")
    run(*sign, "sign", "--ks", key, "--ks-pass", "env:TAILBRIDGE_KS_PASS",
        "--key-pass", "env:TAILBRIDGE_KS_PASS", "--ks-key-alias", "tailbridge",
        "--min-sdk-version", "26", "--out", apk, "aligned.apk", cwd=work, env=env)
    run(*sign, "verify", "--print-certs", apk, cwd=work)
    run(align, "-c", "4", apk, cwd=work)
    meta = run(bt / "aapt.exe", "dump", "badging", apk, capture=True)
    if f"versionCode='{int(code)}' versionName='{version}'" not in meta:
        raise ValueError("APK 与 module.prop 的版本不一致")
    return apk


def arm64(path):
    data = require(path).read_bytes()
    if data[:6] != b"\x7fELF\x02\x01" or data[18:20] != b"\xb7\x00":
        raise ValueError(f"不是 Linux ARM64 可执行文件: {path}")
    return data


def build_modules(work, version, apk):
    print("编译 tb-guard 并打包 ARM64 模块", flush=True)
    guard = work / "tb-guard-arm64"
    ndk = Path(os.environ.get("ANDROID_NDK_HOME", BUILD / "android-ndk-r27d"))
    clang = require(ndk / "toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe")
    run(clang, "--target=aarch64-linux-android26", "-std=c++20", "-Oz", "-Wall", "-Werror",
        "-fno-exceptions", "-fno-rtti", "-nostdlib++", "-Wl,-z,max-page-size=16384", "-s",
        ANDROID / "guard/guard.cpp", "-o", guard)
    files = (ROOT / "tools/module-files.txt").read_text("utf-8").splitlines()
    sh = git_shell()
    notices = ROOT / "docs/THIRD-PARTY-NOTICES.md"
    contents = {path.name: require(path).read_text("utf-8-sig").encode()
                for path in (ROOT / "LICENSE", notices)}
    for name in files:
        data = require(MODULE / name).read_text("utf-8-sig").encode()
        if data.startswith(b"#!") or name.startswith("tailscale/scripts/"):
            run(sh, "-n", data=data)
        contents[name] = data
    contents["app/TailBridge.apk"] = apk.read_bytes()
    contents["tailscale/clipboard/bridge.dex"] = require(work / "module-dex/classes.dex").read_bytes()
    contents["tailscale/bin/tb-guard-arm64"] = arm64(guard)
    modules = []
    for full in (False, True):
        if full:
            for name in ("tailscaled-arm64", "jq-arm64"):
                source = BUILD / "seed-bin" / name
                if name == "tailscaled-arm64" and os.environ.get("TS_ANDROID_CORE"):
                    source = Path(os.environ["TS_ANDROID_CORE"])
                contents["tailscale/bin/" + name] = arm64(source)
            if b"TailBridge-ABI-2" not in contents["tailscale/bin/tailscaled-arm64"]:
                raise ValueError("需要定制核心 ABI 2，请设置 TS_ANDROID_CORE")
        path = work / ("Tailscaled-Reborn-" + version + ("-full" if full else "") + ".zip")
        with zipfile.ZipFile(path, "w") as z:
            for name, data in contents.items():
                info = zipfile.ZipInfo(name)
                info.create_system = 3
                exe = name.startswith(("tailscale/scripts/", "tailscale/bin/")) or data.startswith(b"#!")
                info.external_attr = (0o100755 if exe else 0o100644) << 16
                z.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
        with zipfile.ZipFile(path) as z:
            if z.testzip() or set(z.namelist()) != set(contents) or z.read("app/TailBridge.apk") != contents["app/TailBridge.apk"]:
                raise ValueError(f"模块校验失败: {path.name}")
        modules.append(path)
    return modules


def build_windows(work, version):
    print("构建 Windows x64 桌面端", flush=True)
    script = require(ROOT / "desktop/windows/Native/build.ps1")
    run(tool("pwsh"), "-NoProfile", "-File", script)
    exe = require(BUILD / "native/TailBridge.exe")
    with exe.open("rb") as f:
        if f.read(2) != b"MZ":
            raise ValueError("Windows 可执行文件格式错误")
    # dist/TailBridge.exe may be the user's running tray receiver.
    product = work / f"TailBridge-{version}.exe"
    shutil.copy2(exe, product)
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
    parser = argparse.ArgumentParser(description="构建 TailBridge 与 Tailscaled Reborn，默认全部构建。")
    parser.add_argument("target", choices=["all", "android", "apk", "windows"], nargs="?", default="all",
                        help="all 全部 / android APK 和两种模块 / apk 仅应用 / windows 仅桌面端")
    parser.add_argument("--subdir", help="在 dist 下使用独立输出目录")
    args = parser.parse_args()
    if args.subdir is not None and not re.fullmatch(r"[a-zA-Z0-9_-]+", args.subdir):
        parser.error("输出子目录仅允许字母、数字、下划线和连字符")
    target = args.target
    version, code = version_info()
    BUILD.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="package-", dir=BUILD))
    print(f"版本 {version} ({code})  目标 {target}\n工作目录 {work}", flush=True)
    products = []
    if target != "windows":
        apk = build_apk(work, version, code)
        products.append(apk)
        if target != "apk":
            products.extend(build_modules(work, version, apk))
    if target in ("windows", "all"):
        products.append(build_windows(work, version))
    publish(work, products, version, target, DIST / (args.subdir or ""))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError, zipfile.BadZipFile) as exc:
        print(f"打包失败: {exc}", file=sys.stderr)
        sys.exit(1)
