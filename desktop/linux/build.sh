#!/usr/bin/env bash
# Build with the native Debian toolkit, or the multiarch development packages.
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
case $(uname -m) in
    x86_64|amd64) native=amd64 ;;
    aarch64|arm64) native=arm64 ;;
    *) echo "unsupported Linux build host: $(uname -m)" >&2; exit 2 ;;
esac
arch=$native
tests=OFF
while (($#)); do
    case $1 in
        -Tests|--tests) tests=ON; shift ;;
        --arch) arch=${2:?missing architecture}; shift 2 ;;
        *) echo "usage: $0 [--tests] [--arch amd64|arm64]" >&2; exit 2 ;;
    esac
done
case $arch in amd64|arm64) ;; *) echo "unsupported Debian architecture: $arch" >&2; exit 2 ;; esac
# Keep test-only binaries and flags out of the release's CMake cache.
if [[ $tests == ON ]]; then
    build="$root/build/linux-tests"
    [[ $arch == "$native" ]] || build+="-$arch"
else
    build="$root/build/linux"
    [[ $arch == amd64 ]] || build+="-$arch"
fi
cross=()
if [[ $arch != "$native" ]]; then
    triplet=$(dpkg-architecture -a"$arch" -qDEB_HOST_GNU_TYPE)
    compiler=$(command -v "$triplet-g++") || { echo "install g++-$triplet" >&2; exit 1; }
    multiarch=$(dpkg-architecture -a"$arch" -qDEB_HOST_MULTIARCH)
    export PKG_CONFIG_LIBDIR="/usr/lib/$multiarch/pkgconfig:/usr/share/pkgconfig"
    unset PKG_CONFIG_PATH
    case $arch in arm64) cpu=aarch64 ;; amd64) cpu=x86_64 ;; esac
    cross=(-DCMAKE_SYSTEM_NAME=Linux "-DCMAKE_SYSTEM_PROCESSOR=$cpu" "-DCMAKE_CXX_COMPILER=$compiler")
fi
version=$(sed -n 's/^version=//p' "$root/android/module/module.prop" | head -n 1)
cmake -S "$root/desktop/linux" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DTAILNOVA_VERSION="$version" \
    "-DNATIVE_TESTS:BOOL=$tests" "${cross[@]}"
cmake --build "$build" --parallel "${TAILNOVA_JOBS:-4}"
