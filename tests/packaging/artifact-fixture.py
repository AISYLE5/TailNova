"""Artifact checks against synthetic products, never installed binaries."""
import importlib.util
import lzma
from pathlib import Path
import tempfile
import unittest


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


HERE = Path(__file__).resolve().parent
nsis = load(HERE.parent / "desktop/windows/package-arch.py", "nsis_fixture")


class ArtifactFixture(unittest.TestCase):
    def test_nsis_solid_payload_read_only(self):
        raw = b"synthetic compressed payload" * 20
        filters = [{"id": lzma.FILTER_LZMA1, "dict_size": 4096, "lc": 3, "lp": 0, "pb": 2}]
        packed = lzma.compress(raw, format=lzma.FORMAT_RAW, filters=filters)
        header = b"MZ" + b"\xef\xbe\xad\xdeNullsoftInst" + b"\0"*8 + bytes([93]) + (4096).to_bytes(4,"little")
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "fixture.exe"
            path.write_bytes(header + packed)
            self.assertEqual(nsis.contents(path), raw)
            path.write_bytes(header + packed[:8])
            with self.assertRaises(ValueError): nsis.contents(path)


if __name__ == "__main__":
    unittest.main()
