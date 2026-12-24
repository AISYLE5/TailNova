"""Synthetic, offline regression tests of Android artifact verification."""
from contextlib import redirect_stdout
import gzip
import hashlib
import io
import json
from pathlib import Path
import struct
import tarfile
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from check_core import CORE_ENTRY, ELF_HEADER, LINKER, PROGRAM_HEADER, check


VERSION = "1.2.3"
COMMIT = "123456789" + "a" * 31
LONG_VERSION = f"{VERSION}-t{COMMIT[:9]}"
ASSET = f"tailscale_{VERSION}_arm64.tgz"


def elf(machine=183, linker=LINKER, payload=None):
    if payload is None:
        payload = b"TailNova-ABI-4\0" + LONG_VERSION.encode("ascii") + b"\0"
    offset = ELF_HEADER.size + 2 * PROGRAM_HEADER.size
    entry = offset + len(linker)
    length = entry + len(payload)
    header = ELF_HEADER.pack(b"\x7fELF\x02\x01\x01" + b"\0" * 9, 3, machine,
                             1, entry, ELF_HEADER.size, 0, 0, ELF_HEADER.size,
                             PROGRAM_HEADER.size, 2, 0, 0, 0)
    interp = PROGRAM_HEADER.pack(3, 0, offset, 0, 0, len(linker), len(linker), 1)
    load = PROGRAM_HEADER.pack(1, 5, 0, 0, 0, length, length, 4096)
    return header + interp + load + linker + payload


class CoreFixtures(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="tailnova-core-fixture-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.binary = elf()
        self.meta = {"version": VERSION, "tag": f"v{VERSION}-android", "longVersion": LONG_VERSION,
                     "gitCommit": COMMIT, "assets": {"arm64": ASSET}}
        self.write_metadata()
        self.write_archive()

    def write_metadata(self):
        (self.root / "latest.json").write_text(json.dumps(self.meta), encoding="utf-8")

    def write_archive(self, name="tailscaled", mode=0o755, binary=None, extra=False, link=False, trailing=False):
        binary = self.binary if binary is None else binary
        raw = io.BytesIO()
        with tarfile.open(fileobj=raw, mode="w", format=tarfile.USTAR_FORMAT) as archive:
            member = tarfile.TarInfo(name)
            member.mode = mode
            if link:
                member.type = tarfile.SYMTYPE
                member.linkname = "../outside"
                archive.addfile(member)
            else:
                member.size = len(binary)
                archive.addfile(member, io.BytesIO(binary))
            if extra:
                archive.addfile(tarfile.TarInfo("unexpected"))
        data = raw.getvalue() + (b"x" * 512 if trailing else b"")
        compressed = gzip.compress(data)
        (self.root / ASSET).write_bytes(compressed)
        (self.root / "SHA256SUMS").write_bytes(f"{hashlib.sha256(compressed).hexdigest()}  {ASSET}\n".encode("ascii"))

    def verify(self, **kwargs):
        with redirect_stdout(io.StringIO()):
            check(self.root, **kwargs)

    def test_valid_release_and_copies(self):
        seed = self.root / "seed"
        seed.write_bytes(self.binary)
        module = self.root / "full.zip"
        with ZipFile(module, "w") as archive:
            archive.writestr(CORE_ENTRY, self.binary)
        self.verify(seed=seed, module=module)
        self.verify()

    def test_checksum_mismatch(self):
        (self.root / "SHA256SUMS").write_bytes(f"{'0' * 64}  {ASSET}\n".encode("ascii"))
        with self.assertRaisesRegex(ValueError, "SHA256 mismatch"):
            self.verify()

    def test_checksum_extra_entry(self):
        manifest = self.root / "SHA256SUMS"
        manifest.write_bytes(manifest.read_bytes() * 2)
        with self.assertRaisesRegex(ValueError, "single SHA256SUMS"):
            self.verify()

    def test_metadata_mismatch(self):
        cases = {"version": "../1.2.3", "tag": "v1.2.4-android", "gitCommit": "not-a-hash",
                 "longVersion": "1.2.3-tfffffffff", "assets": {"arm64": "../" + ASSET}}
        for key, value in cases.items():
            with self.subTest(key=key):
                old = self.meta[key]
                self.meta[key] = value
                self.write_metadata()
                with self.assertRaises(ValueError):
                    self.verify()
                self.meta[key] = old

    def test_duplicate_metadata_field(self):
        path = self.root / "latest.json"
        path.write_text(path.read_text(encoding="utf-8").replace('"version":', '"version":"1.2.3","version":'),
                        encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Duplicate JSON field"):
            self.verify()

    def test_unsafe_tar_members(self):
        cases = ({"name": "../tailscaled"}, {"name": "/tailscaled"}, {"name": "dir/tailscaled"},
                 {"mode": 0o644}, {"link": True}, {"extra": True}, {"trailing": True})
        for case in cases:
            with self.subTest(case=case):
                self.write_archive(**case)
                with self.assertRaises(ValueError):
                    self.verify()

    def test_bounded_tar(self):
        with patch("check_core.MAX_ARCHIVE", 1024):
            with self.assertRaisesRegex(ValueError, "Oversized core tar"):
                self.verify()
        with patch("check_core.MAX_BINARY", len(self.binary) - 1):
            with self.assertRaisesRegex(ValueError, "one ordinary executable"):
                self.verify()

    def test_bad_elf_abi_or_version(self):
        cases = (elf(machine=62), elf(linker=b"/lib/ld-linux-aarch64.so.1\0"),
                 elf(payload=b"TailNova-ABI-3\0" + LONG_VERSION.encode("ascii")),
                 elf(payload=b"TailNova-ABI-4\0"), b"\x7fELF")
        for i, binary in enumerate(cases):
            with self.subTest(case=i):
                self.write_archive(binary=binary)
                with self.assertRaises(ValueError):
                    self.verify()

    def test_mismatching_seed_and_module(self):
        seed = self.root / "seed"
        seed.write_bytes(self.binary + b"changed")
        with self.assertRaisesRegex(ValueError, "Seed core differs"):
            self.verify(seed=seed)
        module = self.root / "full.zip"
        with ZipFile(module, "w") as archive:
            archive.writestr(CORE_ENTRY, self.binary + b"changed")
        with self.assertRaisesRegex(ValueError, "Full module core differs"):
            self.verify(module=module)
        with ZipFile(module, "w") as archive:
            archive.writestr("other", self.binary)
        with self.assertRaisesRegex(ValueError, "exactly one bounded"):
            self.verify(module=module)


if __name__ == "__main__":
    unittest.main()
