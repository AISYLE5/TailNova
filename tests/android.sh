#!/bin/sh
# Pure JVM tests for the Android app. Run from the repository root with a JDK;
# no Android SDK is required.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"
src=android/app/src
tests="$src/test/java/com/aisyle/tailnova"

mkdir -p build/work/tests
work=$(mktemp -d build/work/tests/android-tests.XXXXXX)
trap 'rm -rf "$work"' EXIT HUP INT TERM

javac -encoding UTF-8 --release 11 \
    -sourcepath "$src/main/java" \
    "$src/module/java/com/aisyle/tailnova/ClipRefresh.java" \
    "$src"/shared/java/com/aisyle/tailnova/*.java \
    -d "$work" \
    "$tests"/*.java

for file in "$tests"/*Test.java; do
    class=${file##*/}
    class=${class%.java}
    java -cp "$work" "com.aisyle.tailnova.$class"
done
