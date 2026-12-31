#!/usr/bin/env python3
"""Run TailNova's isolated test suites on the current host (no installation)."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
WINDOWS = sys.platform == "win32"
LINUX = sys.platform.startswith("linux")
SUITES = {
    "quick": "Python fixtures, Android JVM and host Go tests; no SDK or native desktop build",
    "android": "Android JVM/SDK, host Go bridge and Linux-only module/guard tests",
    "android-runtime": "Linux-only module script and native guard fixtures (no JDK/SDK)",
    "desktop": "Current platform's native, UI, protocol, installer-fixture, updater and core tests",
    "desktop-core": "Pinned private-core overlay and synthetic Go routing/authorization tests",
    "packaging": "Portable Python packaging, cache, checksum and policy fixtures; no build",
    "artifacts": "Validate existing dist formats, ZIP contents and SHA256; no build",
    "release": "Verify pinned installers, signed local feeds and core archives offline",
    "all": "All safe source test suites for this host; excludes artifacts and real-machine tests",
}


def safe_environment():
    env = os.environ.copy()
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    # A normal run may inherit variables from a previous manual acceptance
    # test, cross-build, or filtered Go invocation. Never let these opt in to
    # real state or disable assertions/omit cases in the default suites.
    for key in ("TN_NATIVE_TEST", "TN_NATIVE_DIR", "TN_NATIVE_FIXTURE", "TN_NETNS", "TN_TEST_DIR",
                "TN_TEST_INSTALLED_SCM", "TN_TEST_SWITCH_USER_UNITS", "TAILNOVA_TEST_ARCHIVE",
                "PYTHONOPTIMIZE", "GOOS", "GOARCH", "GOFLAGS", "CGO_ENABLED",
                "TAILNOVA_RELEASE_BUILD", "TAILNOVA_RELEASE_PUBLIC_KEY", "TAILNOVA_RELEASE_PRIVATE_KEY_FILE",
                "TAILNOVA_APK_CERT_SHA256", "TAILNOVA_KEYSTORE", "TAILNOVA_KS_PASS"):
        env.pop(key, None)
    env["GOWORK"] = "off"
    return env


def executable(name, explicit=None, fallback=None):
    if explicit:
        path = shutil.which(explicit)
        if not path and Path(explicit).is_file():
            path = explicit
        if not path:
            raise RuntimeError(f"Configured {name} executable was not found: {explicit}")
    else:
        path = shutil.which(name)
        if not path and fallback and fallback.is_file():
            path = str(fallback)
        if not path:
            raise RuntimeError(f"Required tool not found: {name}")
    return str(Path(path).resolve())


def run(label, command, env):
    command = [str(part) for part in command]
    print(f"\n=== {label} ===", flush=True)
    subprocess.run(command, cwd=ROOT, env=env, check=True)


def python_test(path, env, *args):
    run(path, [sys.executable, HERE / path, *args], env)


def go_tool(env):
    return executable("go", env.get("GO"), ROOT / "build/toolchain/go/bin" / ("go.exe" if WINDOWS else "go"))


def go_test(module, env, *packages):
    run(f"Go {module}", [go_tool(env), "-C", ROOT / module, "test", "-mod=readonly", "-count=1",
                        "-timeout=120s", *packages], env)


def packaging(env):
    python_test("packaging/test.py", env, "offline")


def java_tests(env, suite):
    python_test("android/test.py", env, suite)


def bridge_tests(env):
    go_test("tools/android/core", env, "./bridge", *(["./route"] if LINUX else []))


def updater_tests(env):
    go_test("desktop/updater", env, "./...")


def android_runtime(env):
    if not LINUX:
        raise RuntimeError("Android module/guard fixtures require Linux; run android-runtime in a Linux VM")
    run("Android module", [executable("sh"), HERE / "android/module.sh"], env)
    python_test("android/relay.py", env)
    python_test("android/guard.py", env)


def desktop(env, no_build):
    # The Windows native runner uses Go for its real protocol interoperability
    # test and the updater. Linux runs the updater host tests separately.
    env = dict(env)
    env["GO"] = go_tool(env)
    if WINDOWS:
        command = [executable("pwsh"), "-NoProfile", "-File", HERE / "desktop/windows/test.ps1"]
        if no_build:
            command += ["-SkipBuild"]
        run("Windows native tests", command, env)
    elif LINUX:
        command = [executable("bash"), HERE / "desktop/linux/test.sh"]
        if no_build:
            command += ["--no-build"]
        run("Linux native tests", command, env)
        updater_tests(env)
    else:
        raise RuntimeError("Native desktop tests support Windows and Linux only")


def desktop_core(env):
    platform = "windows" if WINDOWS else "linux" if LINUX else None
    if platform is None:
        raise RuntimeError("Desktop core tests support Windows and Linux only")
    env = dict(env)
    env["GO"] = go_tool(env)
    python_test("desktop/core-bypass/check.py", env, "--system", platform, "--go-test", "--cli-build")


def artifacts(env):
    python_test("packaging/test.py", env, "artifacts")
    version = next((line.split("=", 1)[1].strip() for line in
                    (ROOT / "android/module/module.prop").read_text("utf-8-sig").splitlines()
                    if line.startswith("version=")), None)
    if not version:
        raise RuntimeError("Missing version in android/module/module.prop")
    dist = ROOT / "dist"
    stem = dist / f"TailNova-{version}"
    full = f"{stem}-full.zip"
    python_test("android/check_package.py", env, f"{stem}.zip", full, f"{stem}.apk")
    if (dist / "latest.json").exists() or (dist / "SHA256SUMS").exists() or any(dist.glob("tailscale_*_arm64.tgz")):
        python_test("android/check_core.py", env, dist, "--module", full)
    elif (dist / "core").exists():
        channel = json.loads((dist / "feeds/android-core-update.json").read_text("utf-8"))
        python_test("android/check_core.py", env, dist / "core", "--asset", channel["assets"]["arm64"], "--module", full)
    else:
        print("SKIP Android core release archive: no candidate in dist", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     epilog="Real-machine installer, namespace and release smoke tests are explicit opt-in; see tests/README.md.")
    parser.add_argument("suite", nargs="?", choices=SUITES, default="all")
    parser.add_argument("--list", action="store_true", help="List test suites and requirements")
    parser.add_argument("--no-build", action="store_true", help="Use existing native binaries (desktop/all only)")
    args = parser.parse_args()
    if args.list:
        for name, description in SUITES.items():
            print(f"{name:16} {description}")
        return
    if args.no_build and args.suite not in ("desktop", "all"):
        parser.error("--no-build applies only to desktop or all")
    env = safe_environment()
    try:
        if args.suite in ("desktop", "all") and not (WINDOWS or LINUX):
            parser.error("Desktop tests support Windows and Linux; choose quick/android/packaging on this host")
        if args.suite in ("quick", "packaging", "all"):
            packaging(env)
        if args.suite == "quick":
            java_tests(env, "jvm")
            bridge_tests(env)
            updater_tests(env)
        if args.suite in ("android", "all"):
            java_tests(env, "all")
            # The Windows desktop suite runs the complete Go bridge tests with
            # its native interoperability fixture; do not run them twice.
            if not (WINDOWS and args.suite == "all"):
                bridge_tests(env)
            if LINUX:
                android_runtime(env)
            else:
                print("SKIP Linux-only Android module/guard fixtures: run android-runtime in a Linux VM", flush=True)
        if args.suite == "android-runtime":
            android_runtime(env)
        if args.suite in ("desktop", "all"):
            desktop(env, args.no_build)
        if args.suite in ("desktop", "desktop-core", "all"):
            desktop_core(env)
        if args.suite == "artifacts":
            artifacts(env)
        if args.suite == "release":
            run("Local release", [sys.executable, ROOT / "tools/release.py", "check"], env)
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"FAIL {args.suite}: {exc}\n")
    print(f"\nPASS {args.suite}", flush=True)


if __name__ == "__main__":
    main()
