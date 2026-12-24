"""Artifact checks against synthetic products, never installed binaries."""
import contextlib
import importlib.util
import io
import lzma
from pathlib import Path
import tempfile
import unittest
import zipfile


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


HERE = Path(__file__).resolve().parent
suite = load(HERE / "test.py", "artifact_suite")
nsis = load(HERE.parent / "desktop/windows/package-arch.py", "nsis_fixture")


class ArtifactFixture(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dist = Path(tmp.name)
        self.version = "1.2.3"
        self.groups = suite.groups(self.version)
        self.names = sum(self.groups.values(), [])
        for name in self.names:
            p = self.dist / name
            if p.suffix in (".apk", ".zip"):
                with zipfile.ZipFile(p, "w") as archive:
                    archive.writestr("sample", b"fixture")
            else:
                p.write_bytes(b"MZfixture" if p.suffix == ".exe" else b"!<arch>\nfixture")
        self.hashes = {n: suite.digest(self.dist / n) for n in self.names}
        self.groups[""] = self.names
        self.groups["apk"] = self.groups["android"][:1]
        for target, names in self.groups.items():
            self.manifest(target).write_text("".join(f"{self.hashes[n]}  {n}\n" for n in names), "ascii")

    def manifest(self, target):
        suffix = f"-{target}" if target else ""
        return self.dist / f"SHA256SUMS-{self.version}{suffix}.txt"

    def verify(self):
        with contextlib.redirect_stdout(io.StringIO()):
            suite.artifacts(self.dist, self.version)

    def test_complete(self):
        self.verify()

    def test_missing_product(self):
        (self.dist / self.names[0]).unlink()
        with self.assertRaises(FileNotFoundError): self.verify()

    def test_tampered_product(self):
        (self.dist / self.groups["windows"][0]).write_bytes(b"MZchanged")
        with self.assertRaisesRegex(ValueError, "Manifest mismatch"): self.verify()

    def test_manifest_duplicate_foreign_and_missing_entry(self):
        aggregate = self.manifest("")
        original = aggregate.read_text("ascii")
        first = original.splitlines()[0]
        for replacement in (original + first + "\n", original + "0"*64 + "  ../foreign\n", original.removeprefix(first + "\n")):
            with self.subTest(replacement=replacement), self.assertRaises(ValueError):
                aggregate.write_text(replacement, "ascii")
                self.verify()

    def test_nsis_solid_payload_read_only(self):
        raw = b"synthetic compressed payload" * 20
        filters = [{"id": lzma.FILTER_LZMA1, "dict_size": 4096, "lc": 3, "lp": 0, "pb": 2}]
        packed = lzma.compress(raw, format=lzma.FORMAT_RAW, filters=filters)
        header = b"MZ" + b"\xef\xbe\xad\xdeNullsoftInst" + b"\0"*8 + bytes([93]) + (4096).to_bytes(4,"little")
        path = self.dist / "fixture.exe"
        path.write_bytes(header + packed)
        self.assertEqual(nsis.contents(path), raw)
        path.write_bytes(header + packed[:8])
        with self.assertRaises(ValueError): nsis.contents(path)


if __name__ == "__main__":
    unittest.main()
