"""Synthetic, offline regression tests of Android artifact verification."""
from contextlib import redirect_stdout
import gzip
import hashlib
import os
import io
import json
from pathlib import Path
import struct
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from check_core import CORE_ENTRY, CORE_FEED_PATH, CORE_RELEASE_PATH, ELF_HEADER, LINKER, PROGRAM_HEADER, check

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.android.core import feed, artifact


VERSION = "1.2.3"
COMMIT = "123456789" + "a" * 31
LONG_VERSION = f"{VERSION}-t{COMMIT[:9]}"
ASSET = f"tailscale_{VERSION}_abi1_r1_arm64.tgz"


def elf(machine=183, linker=LINKER, payload=None):
    if payload is None:
        payload = b"TailNova-ABI-1\0" + LONG_VERSION.encode("ascii") + b"\0" + CORE_FEED_PATH + CORE_RELEASE_PATH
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
        self.meta = {"revision":1,"size":1,"sha256":"a"*64,"version": VERSION, "tag": "core", "longVersion": LONG_VERSION,
                     "gitCommit": COMMIT, "assets": {"arm64": ASSET}}
        self.write_metadata()
        self.write_archive()

    def test_reproducible_release_archive(self):
        binary=self.root/"binary";binary.write_bytes(self.binary)
        a=self.root/"a.tgz";b=self.root/"b.tgz"
        os.utime(binary,(100,100));artifact.archive_core(binary,a)
        os.utime(binary,(9999,9999));binary.chmod(0o700);artifact.archive_core(binary,b)
        self.assertEqual(a.read_bytes(),b.read_bytes())
        artifact.release(binary,self.root,VERSION,1,COMMIT)
        self.assertNotIn(b"\r", (self.root/"SHA256SUMS").read_bytes())
        self.verify(seed=binary)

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
        self.meta.update(size=len(compressed),sha256=hashlib.sha256(compressed).hexdigest());self.write_metadata()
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

    def test_checksum_mismatch(self):
        (self.root / "SHA256SUMS").write_bytes(f"{'0' * 64}  {ASSET}\n".encode("ascii"))
        with self.assertRaisesRegex(ValueError, "SHA256 mismatch"):
            self.verify()

    def test_versioned_sidecars(self):
        (self.root / (ASSET+".json")).write_bytes((self.root/"latest.json").read_bytes())
        checksum = self.root / (ASSET+".sha256")
        checksum.write_bytes((self.root/"SHA256SUMS").read_bytes())
        self.verify(asset_name=ASSET)
        checksum.write_bytes(f"{'0'*64}  {ASSET}\n".encode("ascii"))
        with self.assertRaisesRegex(ValueError, "SHA256 mismatch"):
            self.verify(asset_name=ASSET)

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
        cases = ({"name": "../tailscaled"}, {"mode": 0o644}, {"link": True}, {"extra": True}, {"trailing": True})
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
                 elf(payload=b"TailNova-ABI-4\0" + LONG_VERSION.encode("ascii") + CORE_FEED_PATH + CORE_RELEASE_PATH),
                 elf(payload=b"TailNova-ABI-10\0" + LONG_VERSION.encode("ascii") + CORE_FEED_PATH + CORE_RELEASE_PATH),
                 elf(payload=b"TailNova-ABI-1\0"), b"\x7fELF")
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


class FeedFixtures(unittest.TestCase):
    def setUp(self):
        # Synthetic candidates below are deliberately unsigned. Isolate only
        # this fixture, even when invoked by the production build job.
        mode = patch.dict(os.environ, {"TAILNOVA_RELEASE_BUILD": "0"})
        mode.start()
        self.addCleanup(mode.stop)
        self.temp = tempfile.TemporaryDirectory(prefix="tailnova-feed-fixture-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.current = self.root / "feed.json"
        self.candidate = self.root / "latest.json"
        self.repo = "AISYLE5/TailNova"
        self.current.write_text(json.dumps({"repo": self.repo, "status": "unpublished"}), encoding="utf8")
        self.make_candidate("1.10.0")

    def test_release_rejects_unsigned_candidate(self):
        before = self.current.read_bytes()
        with patch.dict(os.environ, {"TAILNOVA_RELEASE_BUILD": "1"}):
            with self.assertRaisesRegex(ValueError, "Refusing unsigned"):
                feed.advance(self.candidate, self.current, self.repo)
        self.assertEqual(before, self.current.read_bytes())

    def make_candidate(self, version, commit=COMMIT):
        self.candidate.write_text(json.dumps({"revision":1,"size":1,"sha256":"a"*64,"version": version, "tag": "core",
            "gitCommit": commit, "longVersion": f"{version}-t{commit[:9]}",
            "assets": {"arm64": f"tailscale_{version}_abi1_r1_arm64.tgz"}}), encoding="utf8")

    def test_legacy_feed_rejected_without_replacement(self):
        feed.advance(self.candidate, self.current, self.repo)
        current=json.loads(self.current.read_text())
        old_name=current["assets"]["arm64"]
        for asset in (old_name.replace("_abi1_", "_abi4_"), old_name.replace("_abi1_r1_arm64", "_arm64")):
            legacy=dict(current,assets={"arm64":asset})
            if asset.endswith("_arm64.tgz") and "_r" not in asset:
                del legacy["revision"]
            self.current.write_text(json.dumps(legacy))
            before=self.current.read_bytes()
            with self.assertRaises(ValueError):
                feed.advance(self.candidate, self.current, self.repo)
            self.assertEqual(self.current.read_bytes(),before)

    def test_first_publication_and_unchanged_timestamp(self):
        with patch("tools.android.core.feed.time.time", return_value=1234):
            self.assertEqual(feed.advance(self.candidate, self.current, self.repo), "newer")
        previous = self.current.read_bytes()
        self.assertEqual(json.loads(previous)["publishedAtEpoch"], 1234)
        with patch("tools.android.core.feed.time.time", return_value=5678):
            self.assertEqual(feed.advance(self.candidate, self.current, self.repo.lower()), "same")
        self.assertEqual(self.current.read_bytes(), previous)

    def test_stale_candidate_cannot_downgrade_feed(self):
        feed.advance(self.candidate, self.current, self.repo)
        previous = self.current.read_bytes()
        self.make_candidate("1.9.99")
        self.assertEqual(feed.advance(self.candidate, self.current, self.repo), "older")
        self.assertEqual(self.current.read_bytes(), previous)
        self.make_candidate("1.11.0")
        self.assertEqual(feed.advance(self.candidate, self.current, self.repo), "newer")
        self.assertEqual(feed.published(self.current, self.repo)["version"], "1.11.0")

    def test_same_version_different_commit_is_rejected(self):
        feed.advance(self.candidate, self.current, self.repo)
        previous = self.current.read_bytes()
        self.make_candidate("1.10.0", "b" * 40)
        with self.assertRaisesRegex(ValueError, "different upstream metadata"):
            feed.advance(self.candidate, self.current, self.repo)
        self.assertEqual(self.current.read_bytes(), previous)

    def test_invalid_feed_fails_closed(self):
        invalid = (b"{", b'{"repo":"some/other","status":"unpublished"}',
            b'{"repo":"AISYLE5/TailNova","status":"unknown"}',
            b'{"repo":"AISYLE5/TailNova","repo":"AISYLE5/TailNova","status":"unpublished"}',
            b'{"repo":"AISYLE5/TailNova","version":"1.2.3"}', b" " * 16385)
        for data in invalid:
            with self.subTest(data=data[:80]):
                self.current.write_bytes(data)
                with self.assertRaises((ValueError, TypeError, KeyError)):
                    feed.advance(self.candidate, self.current, self.repo)
                self.assertEqual(self.current.read_bytes(), data)
        self.current.unlink()
        with self.assertRaises(FileNotFoundError):
            feed.advance(self.candidate, self.current, self.repo)


if __name__ == "__main__":
    unittest.main()
