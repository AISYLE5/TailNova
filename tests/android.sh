#!/bin/sh
# Pure JVM tests. Run from the repository root with a JDK, no Android SDK required.
set -eu
mkdir -p build
out=$(mktemp -d build/android-tests.XXXXXX)
src=android/app/src/main/java
tests=android/app/src/test/java/com/paras/tailbridge

javac -encoding UTF-8 --release 11 -sourcepath "$src" -d "$out" "$tests"/*Test.java
for file in "$tests"/*Test.java; do
    class=${file##*/}
    java -cp "$out" "com.paras.tailbridge.${class%.java}"
done
