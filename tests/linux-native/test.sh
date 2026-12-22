#!/usr/bin/env bash
# Build and run the Linux native unit, protocol and GTK clipboard tests.
set -euo pipefail

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
build="$root/build/linux-tests"

cmake -S "$root/desktop/linux" -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DNATIVE_TESTS=ON
cmake --build "$build" --parallel "${TAILNOVA_JOBS:-4}"

fixture=$(mktemp -d "${TMPDIR:-/tmp}/tailnova-linux-tests.XXXXXX")
trap 'rm -rf "$fixture"' EXIT HUP INT TERM
mkdir -p "$fixture/测试目录/空文件夹"
printf 'hello🌐' > "$fixture/测试目录/中文.txt"
head -c 400000 /dev/urandom > "$fixture/测试目录/随机.bin"
: > "$fixture/测试目录/hidden"
printf 'test' > "$fixture/test & 文本.txt"

python3 - "$fixture/image.png" <<'PY'
import struct, sys, zlib

def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)

width, height = 3, 2
pixels = bytes([
    0x11, 0x22, 0x33, 0x55, 0xcc, 0xff, 0xff, 0xff, 0xff, 0xdd, 0x22, 0x99,
    0x12, 0x12, 0x12, 0x78, 0x78, 0x78, 0x00, 0x00, 0x00,
])
raw = b"".join(b"\x00" + pixels[row * width * 3:(row + 1) * width * 3] for row in range(height))
png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
       chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
open(sys.argv[1], "wb").write(png)
PY

"$build/native-tests" "$fixture"
"$build/desktop-transfer"

# Decode the streaming ZIP with an independent implementation.
unzip -t "$fixture/sample.zip" >/dev/null
unzip -q "$fixture/sample.zip" -d "$fixture/extracted"
for name in 中文.txt 随机.bin hidden; do
    cmp "$fixture/测试目录/$name" "$fixture/extracted/测试目录/$name"
done
test -d "$fixture/extracted/测试目录/空文件夹"

stdbuf -oL -eL "$build/native-integration" "$fixture"

xvfb-run -a env GDK_BACKEND=x11 GTK_A11Y=none GSK_RENDERER=cairo "$build/clipboard-test" \
    "$fixture/image.png" "$fixture/test & 文本.txt" "$fixture/测试目录/中文.txt"

echo "PASS linux-native"
