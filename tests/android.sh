#!/bin/sh
# Pure JVM tests. Run from the repository root with a JDK, no Android SDK required.
set -eu
mkdir -p build
out=$(mktemp -d build/android-tests.XXXXXX)
src=android/app/src
tests=android/app/src/test/java/com/paras/tailbridge

javac -encoding UTF-8 --release 11 -sourcepath "$src/main/java" "$src"/module/java/com/paras/tailbridge/ClipJobs.java \
    "$src"/module/java/com/paras/tailbridge/ClipHttp.java \
    "$src"/module/java/com/paras/tailbridge/ClipRefresh.java "$src"/shared/java/com/paras/tailbridge/*.java -d "$out" "$tests"/*Test.java
for file in "$tests"/*Test.java; do
    class=${file##*/}
    java -cp "$out" "com.paras.tailbridge.${class%.java}"
done
