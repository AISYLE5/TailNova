#!/usr/bin/env bash
# Build the native Linux client. Usage: ./desktop/linux/build.sh [-Tests]
set -euo pipefail

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
build="$root/build/linux"
tests=OFF
for arg in "$@"; do
    case "$arg" in
        -Tests|--tests) tests=ON ;;
        *) echo "usage: $0 [-Tests]" >&2; exit 2 ;;
    esac
done

version=$(sed -n 's/^version=//p' "$root/android/module/module.prop" | head -n 1)
cmake -S "$root/desktop/linux" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DTAILNOVA_VERSION="$version" \
    "-DNATIVE_TESTS:BOOL=$tests"
cmake --build "$build" --parallel "${TAILNOVA_JOBS:-4}"
