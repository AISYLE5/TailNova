#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Create disposable desktop fixtures and independently verify streamed ZIPs."""
import argparse
import ctypes
import hashlib
import os
from pathlib import Path
import struct
import zipfile
import zlib

FOLDER = "测试目录"
EMPTY = "空文件夹"
REGULAR = "test & 文本.txt"


def random_bytes():
    # Stable high-entropy stream, independent of Python random implementations.
    return hashlib.shake_256(b"TailNova desktop archive fixture v1").digest(400000)


def initial_files():
    return {"中文.txt": "hello🌐".encode(), "随机.bin": random_bytes(), "hidden": b""}


def all_files():
    return {**initial_files(), "repeated.txt": b"x" * (128 * 1024),
            "already.zip": b"z" * (64 * 1024)}


def png_fixture():
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    width, height = 3, 2
    pixels = bytes.fromhex("112233 55ccff ffffff dd2299 121212 787878")
    raw = b"".join(b"\x00" + pixels[y * width * 3:(y + 1) * width * 3] for y in range(height))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def create(root):
    root.mkdir(parents=True, exist_ok=True)
    if any(root.iterdir()):
        raise ValueError(f"Fixture directory must be empty: {root}")
    folder = root / FOLDER
    (folder / EMPTY).mkdir(parents=True)
    for name, data in initial_files().items():
        (folder / name).write_bytes(data)
    (root / REGULAR).write_bytes(b"test")
    if os.name == "nt":
        # Windows unit tests generate image.png using the actual GDI encoder.
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.SetFileAttributesW.argtypes = (ctypes.c_wchar_p, ctypes.c_uint32)
        kernel32.SetFileAttributesW.restype = ctypes.c_int
        if not kernel32.SetFileAttributesW(str(folder / "hidden"), 2):
            raise ctypes.WinError(ctypes.get_last_error())
    else:
        (root / "image.png").write_bytes(png_fixture())


def check(condition, message):
    if not condition:
        raise ValueError(message)


def verify_zip(archive, files):
    expected = {f"{FOLDER}/": b"", f"{FOLDER}/{EMPTY}/": b""}
    expected.update({f"{FOLDER}/{name}": data for name, data in files.items()})
    with zipfile.ZipFile(archive) as z:
        infos = z.infolist()
        check(len(infos) == len(expected) and {i.filename for i in infos} == set(expected),
              f"Unexpected archive paths in {archive}: {z.namelist()}")
        for info in infos:
            data = expected[info.filename]
            method = zipfile.ZIP_DEFLATED if info.filename.endswith("/repeated.txt") else zipfile.ZIP_STORED
            check(info.is_dir() == info.filename.endswith("/"), f"Wrong entry kind: {info.filename}")
            check(info.compress_type == method, f"Wrong ZIP method: {info.filename}: {info.compress_type}")
            check(info.file_size == len(data) and info.CRC == zlib.crc32(data), f"Wrong size or CRC: {info.filename}")
            check(z.read(info) == data, f"Wrong archive bytes: {info.filename}")
        check(z.testzip() is None, f"CRC validation failed: {archive}")
    print(f"PASS ZIP paths, methods, CRC and exact bytes: {archive.name}")


def verify(root):
    files = all_files()
    for name, data in files.items():
        check((root / FOLDER / name).read_bytes() == data, f"Source fixture changed: {name}")
    check((root / FOLDER / EMPTY).is_dir(), "Missing empty fixture folder")
    check((root / REGULAR).read_bytes() == b"test", "Regular transfer fixture changed")
    verify_zip(root / "sample.zip", files)
    # Both runners verify only after the native unit and integration phases;
    # missing streamed archives must fail, never silently reduce coverage.
    names = ("stream.zip", "batch.zip") if os.name == "nt" else (f"stream-{FOLDER}.zip",)
    for name in names:
        verify_zip(root / name, files)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("create", "verify"))
    parser.add_argument("fixture", type=Path)
    args = parser.parse_args()
    (create if args.command == "create" else verify)(args.fixture)


if __name__ == "__main__":
    main()
