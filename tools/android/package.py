"""Build the Android APK and offline/online modules."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import zipfile

from .core import seed
from .manifest_components import verify_manifest_classes
from ..build_support import BUILD, IS_WINDOWS, ROOT, require, run, tool, go_tool
from ..core_sign import public_key, release_identity

ANDROID = ROOT / "android"
MODULE = ANDROID / "module"
APP = ANDROID / "app"
SRC = APP / "src/main"
EXE = ".exe" if IS_WINDOWS else ""


def git_shell():
    if not IS_WINDOWS:
        return tool("sh")
    git = shutil.which("git")
    roots = list(Path(git).resolve().parents)[:3] if git else []
    return tool("sh", *(root / "bin/sh.exe" for root in roots))


def argfile(work, name, files, *, quote=True):
    # Keep javac and D8 below Windows command-line length limits.
    lines = [f'"{p.as_posix()}"' if quote else p.as_posix() for p in sorted(files)]
    (work / name).write_bytes(("\n".join(lines) + "\n").encode())
    return "@" + name


def signer_java_options(java):
    # apksigner's Conscrypt loads a JNI library. JDKs with the native-access
    # option require this opt-in; older Java launchers (e.g. 11) reject it.
    flag = "--enable-native-access=ALL-UNNAMED"
    probe = subprocess.run([str(java), flag, "-version"], capture_output=True)
    return [flag] if probe.returncode == 0 else []


def build_tools():
    default_sdk = BUILD if IS_WINDOWS else Path.home() / "Android/Sdk"
    sdk = Path(os.getenv("ANDROID_SDK_ROOT") or os.getenv("ANDROID_HOME") or default_sdk)
    bt = BUILD / "android-14"
    if not (bt / f"aapt2{EXE}").is_file():
        bt = sdk / "build-tools/34.0.0"
    return bt, sdk


def verify_apk(apk, version, code, expected_cert, sign, bt):
    certs = run(*sign, "verify", "--print-certs", apk, capture=True)
    if expected_cert:
        fingerprints = re.findall(r"Signer #\d+ certificate SHA-256 digest: ([0-9a-fA-F]{64})", certs)
        if [v.lower() for v in fingerprints] != [expected_cert]:
            raise ValueError("APK signer certificate does not match release pin")
    run(require(bt / f"zipalign{EXE}"), "-c", "4", apk)
    meta = run(require(bt / f"aapt{EXE}"), "dump", "badging", apk, capture=True)
    if f"name='com.aisyle.tailnova' versionCode='{int(code)}' versionName='{version}'" not in meta:
        raise ValueError("APK 与 module.prop 的版本或包名不一致")


def build_apk(work, version, code):
    print("构建并签名 TailNova APK", flush=True)
    bt, sdk = build_tools()
    jar = BUILD / "android-34/android.jar"
    if not jar.is_file():
        jar = sdk / "platforms/android-34/android.jar"
    require(jar)

    release = os.getenv("TAILNOVA_RELEASE_BUILD") == "1"
    expected_cert = os.getenv("TAILNOVA_APK_CERT_SHA256", "").lower()
    if release and (not os.getenv("TAILNOVA_KS_PASS") or not os.getenv("TAILNOVA_KEYSTORE") or not re.fullmatch(r"[a-f0-9]{64}",expected_cert)):
        raise ValueError("Release APK requires the pinned keystore, password and signer SHA-256")
    if release and expected_cert != release_identity()["apkCertificateSHA256"]:
        raise ValueError("Configured APK certificate differs from the pinned identity")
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
        "--java", "gen", "--proguard", "manifest-keep.pro", "--auto-add-overlay", cwd=work)
    shared = list((APP / "src/shared/java").rglob("*.java"))
    for folder, roots in (("dex", (SRC / "java", work / "gen")),
                          ("module-dex", (APP / "src/module/java",))):
        sources = shared + [file for root in roots for file in root.rglob("*.java")]
        output = work / (folder + "-classes")
        run(javac, "-parameters", "-encoding", "UTF-8", "--release", "11", "-Xlint:deprecation", "-classpath", jar,
            "-d", output, argfile(work, folder + "-sources.txt", sources), cwd=work)
        classes = output.rglob("*.class")
        (work / folder).mkdir()
        shrink = folder == "dex" and os.getenv("TAILNOVA_R8", "1") == "1"
        compiler = "R8" if shrink else "D8"
        options = ["--pg-conf", APP / "r8.pro", "--pg-conf", "manifest-keep.pro", "--pg-map-output", work / "mapping.txt"] if shrink else []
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
    sign = [java, *signer_java_options(java), "-jar", require(bt / "lib/apksigner.jar")]
    env = dict(os.environ)
    env["TAILNOVA_KS_PASS"] = ks_pass
    run(*sign, "sign", "--ks", key, "--ks-pass", "env:TAILNOVA_KS_PASS",
        "--key-pass", "env:TAILNOVA_KS_PASS", "--ks-key-alias", "tailnova",
        "--min-sdk-version", "26", "--out", apk, "aligned.apk", cwd=work, env=env)
    verify_apk(apk, version, code, expected_cert, sign, bt)
    with zipfile.ZipFile(apk) as z:
        dexes = (z.read(n) for n in z.namelist() if re.fullmatch(r"classes(?:[2-9]|[1-9][0-9]+)?\.dex", n))
        verify_manifest_classes(manifest, dexes)
    return apk


def arm64(path):
    data = require(path).read_bytes()
    if data[:6] != b"\x7fELF\x02\x01" or data[18:20] != b"\xb7\x00":
        raise ValueError(f"不是 Linux ARM64 可执行文件: {path}")
    return data


def read_module_core():
    """Preflight the exact bytes the full module will ship, before building the APK."""
    source = Path(os.environ.get("TS_ANDROID_CORE") or BUILD / "seed-bin/tailscaled-arm64")
    if not source.is_file():
        raise FileNotFoundError(f"找不到 Android ARM64 定制核心：{source}。"
                                "运行 tools/android/core/build-binaries.sh，或用 TS_ANDROID_CORE 指向已核验的核心。")
    data = arm64(source)
    key=public_key()
    if key and key.encode("ascii") not in data: raise ValueError("Bundled Android core was built with a different release public key")
    required = (b"tailscale.com/drive/driveimpl.(*FileSystemForLocal).HandleConn",
                b"tailscale.com/feature/tailnova.networkDocument", b"/main/feeds/android-core-update.json", b"/releases/download/core/")
    missing = [s for s in required if s not in data]
    if not re.search(rb"TailNova-ABI-1(?![0-9])", data):
        missing.insert(0, b"TailNova-ABI-1")
    if missing:
        raise ValueError(f"Android 核心 {source} 缺少 {', '.join(m.decode() for m in missing)}。"
                         "请用当前源码重新构建核心，或用 TS_ANDROID_CORE 指向已核验的新版核心。")
    if b"tailscale.com/feature/tailnova.(*service).taildrive" in data:
        raise ValueError(f"Android 核心 {source} 仍包含旧版内置文件浏览器，请重新构建。")
    if re.search(rb"TN[0-9]+ health", data) or any(token in data for token in (
        b"tailscale.com/feature/tailnova.inspectHealth", b"tailscale.com/feature/tailnova.(*healthCache).")):
        raise ValueError(f"Android 核心 {source} 仍包含已删除的自定义网络健康功能，请重新构建。")
    seed.verify(source, data, bool(os.getenv("TS_ANDROID_CORE")) and os.getenv("TAILNOVA_RELEASE_BUILD") != "1")
    notices = require(Path(str(source)+".LICENSE")).read_bytes()
    check_notices(notices)
    return data, notices


def check_notices(notices):
    if not notices.startswith((ROOT/"LICENSE").read_bytes()) or b"Tailscale Inc" not in notices:
        raise ValueError("Missing Android core license notices")


def build_modules(work, version, apk, core):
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
    # Installer uses the exact daemon verifier, not the shell tar parser.
    verifier_dir=work / "verify-core"
    verifier_dir.mkdir()
    source=ROOT / "tools/android/core/bridge/release.go"
    (verifier_dir/"release.go").write_text(source.read_text("utf-8").replace("package bridge", "package main", 1),encoding="utf-8")
    shutil.copyfile(ROOT/"tools/android/core/installverify/main.go.fixture",verifier_dir/"main.go")
    verifier=work/"tn-verify-arm64"
    run(go_tool(),"build","-trimpath","-ldflags=-s -w -X main.releasePublicKey="+public_key(),"-o",verifier,"main.go","release.go",cwd=verifier_dir,env=dict(os.environ,GOOS="android",GOARCH="arm64",CGO_ENABLED="0",GOWORK="off",GOFLAGS="",GOTOOLCHAIN="local"))
    files = Path(__file__).with_name("module-files.txt").read_text("utf-8").splitlines()
    sh = git_shell()
    binary, notices = core
    contents = {"LICENSE": notices}
    for name in files:
        data = require(MODULE / name).read_text("utf-8-sig").encode()
        if data.startswith(b"#!") or name.startswith("tailscale/scripts/"):
            run(sh, "-n", data=data)
        contents[name] = data
    contents["app/TailNova.apk"] = apk.read_bytes()
    contents["tailscale/clipboard/bridge.dex"] = require(work / "module-dex/classes.dex").read_bytes()
    contents["tailscale/bin/tn-guard-arm64"] = arm64(guard)
    contents["tailscale/bin/tn-verify-arm64"] = arm64(verifier)
    modules = []
    for full in (False, True):
        if full:
            contents["tailscale/bin/tailscaled-arm64"] = binary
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
