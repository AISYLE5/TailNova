#!/bin/sh
# Pure JVM tests. Run from the repository root with a JDK, no Android SDK required.
set -eu
mkdir -p build
out=$(mktemp -d build/android-tests.XXXXXX)
src=android/app/src
tests=android/app/src/test/java/com/aisyle/tailnova

javac -encoding UTF-8 --release 11 -sourcepath "$src/main/java" "$src"/module/java/com/aisyle/tailnova/ClipRefresh.java "$src"/shared/java/com/aisyle/tailnova/*.java -d "$out" "$tests"/*Test.java
for file in "$tests"/*Test.java; do
    class=${file##*/}
    java -cp "$out" "com.aisyle.tailnova.${class%.java}"
done
