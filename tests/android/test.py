"""Run host-side Android Java tests; the SDK suite needs API 34 android.jar."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SRC = ROOT / "android/app/src"
PACKAGE = Path("com/aisyle/tailnova")
MAIN = SRC / "main/java" / PACKAGE
SHARED = SRC / "shared/java"
JVM = HERE / "jvm"
SDK = HERE / "sdk"


def jdk_tools():
    home = os.environ.get("JAVA_HOME")
    search = str(Path(home).expanduser() / "bin") if home else None
    java = shutil.which("java", path=search)
    javac = shutil.which("javac", path=search)
    if not java or not javac:
        raise RuntimeError("A JDK (Java 11 or newer) is required; set JAVA_HOME or add java and javac to PATH")
    return Path(java).absolute(), Path(javac).absolute()


def sdk_jar():
    candidates = [Path(value).expanduser() / "platforms/android-34/android.jar"
                  for key in ("ANDROID_SDK_ROOT", "ANDROID_HOME")
                  if (value := os.environ.get(key))]
    candidates.append(ROOT / "build/android-34/android.jar")
    if local := os.environ.get("LOCALAPPDATA"):
        candidates.append(Path(local) / "Android/Sdk/platforms/android-34/android.jar")
    candidates.extend((Path.home() / "Android/Sdk/platforms/android-34/android.jar",
                       Path.home() / "Library/Android/sdk/platforms/android-34/android.jar"))
    for candidate in candidates:
        if candidate.is_file():
            return candidate.resolve()
    raise RuntimeError("Missing Android API 34 android.jar; set ANDROID_SDK_ROOT or install/build the Android SDK platform")


def run_suite(kind, java, javac, jar=None):
    source_root = JVM if kind == "jvm" else SDK
    tests = sorted(source_root.rglob("*Test.java"))
    if not tests:
        raise RuntimeError(f"No Android {kind} tests found in {source_root}")
    sources = sorted(source_root.rglob("*.java"))
    if kind == "jvm":
        sources += sorted(SHARED.rglob("*.java"))
        sources.append(SRC / "module/java" / PACKAGE / "ClipRefresh.java")
    else:
        sources += sorted(SHARED.rglob("*.java"))
        sources += [MAIN / "Root.java", MAIN / "Api.java", JVM / PACKAGE / "TestSupport.java"]

    with tempfile.TemporaryDirectory(prefix=f"tailnova-android-{kind}-") as temp:
        work = Path(temp)
        classes = work / "classes"
        classes.mkdir()
        classpath = [str(classes)]
        compile_args = [javac, "-encoding", "UTF-8", "--release", "11",
                        "-sourcepath", SRC / "main/java", "-d", classes]
        if jar is not None:
            compile_args += ["-classpath", jar]
            classpath.append(str(jar))
        else:
            # Do not inherit an unrelated CLASSPATH from the host environment.
            compile_args += ["-classpath", classes]
        print(f"Android {kind}: compiling {len(tests)} tests", flush=True)
        subprocess.run([*compile_args, *sources], cwd=work, check=True)
        for test in tests:
            name = ".".join(test.relative_to(source_root).with_suffix("").parts)
            subprocess.run([java, "-cp", os.pathsep.join(classpath), name], cwd=work, check=True)
    print(f"PASS Android {kind} ({len(tests)} tests)", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("suite", nargs="?", choices=("jvm", "sdk", "all"), default="all")
    args = parser.parse_args()
    try:
        java, javac = jdk_tools()
        if args.suite in ("jvm", "all"):
            run_suite("jvm", java, javac)
        if args.suite in ("sdk", "all"):
            run_suite("sdk", java, javac, sdk_jar())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"FAIL Android tests: {exc}\n")


if __name__ == "__main__":
    main()
