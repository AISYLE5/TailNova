#!/bin/sh
# Pure JVM tests for the Android app. Run from the repository root with a JDK;
# no Android SDK is required.
set -eu

mkdir -p build
work=$(mktemp -d build/android-tests.XXXXXX)
src=android/app/src
tests="$src/test/java/com/aisyle/tailnova"

javac -encoding UTF-8 --release 11 \
    -sourcepath "$src/main/java" \
    "$src/module/java/com/aisyle/tailnova/ClipRefresh.java" \
    "$src"/shared/java/com/aisyle/tailnova/*.java \
    -d "$work" \
    "$tests"/*Test.java

for file in "$tests"/*Test.java; do
    class=${file##*/}
    class=${class%.java}
    echo "== $class =="
    java -cp "$work" "com.aisyle.tailnova.$class"
done
