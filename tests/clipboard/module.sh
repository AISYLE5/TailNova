#!/bin/sh
# Run from the repository root; no phone, clipboard or network required.
set -eu
mkdir -p build
out=$(mktemp -d build/clip-jobs.XXXXXX)
javac -encoding UTF-8 --release 11 -d "$out" \
    share-app/java/com/paras/tailbridge/ClipJobs.java tests/clipboard/ClipJobsTest.java
java -cp "$out" com.paras.tailbridge.ClipJobsTest
