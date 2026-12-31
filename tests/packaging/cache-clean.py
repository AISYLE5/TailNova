"""Synthetic filesystem tests; never remove actual build or release files."""
import contextlib
import io
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools import clean_build_cache as cleaner


class CacheClean(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve() / "checkout"
        self.backup = self.root.parent / "backup"
        self.seed = self.root / "build/seed-bin/desktop"
        self.updater = self.root / "build/core-updater"
        self.current = f"{3:016x}"
        for obj, attr, result in ((cleaner.core, "cache_identity", ({}, self.current)),
                                  (cleaner.updater, "cache_identity", self.current)):
            mocked = patch.object(obj, attr, return_value=result)
            mocked.start()
            self.addCleanup(mocked.stop)

    def cache(self, base, key, target, *, complete=True):
        p = base / f"{key:016x}" / target
        p.mkdir(parents=True)
        files = (cleaner.core.names(target.split("-")[0]) + ["seed.json"] if base == self.seed else
                 ["tailnova.exe" if target.startswith("windows") else "tailnova-update"])
        for name in files if complete else files[:-1]:
            (p / name).write_bytes(b"fixture")
        os.utime(p, (key, key))
        return p.parent

    def clean(self, apply=False):
        with contextlib.redirect_stdout(io.StringIO()):
            return {p for p, _ in cleaner.clean(self.backup if apply else None, self.root)}

    def test_retains_current_previous_incomplete_foreign_and_history(self):
        obsolete = {self.cache(self.seed, 0, "windows-amd64"), self.cache(self.seed, 1, "windows-amd64"), self.cache(self.updater, 1, "linux-arm64")}
        keep = []
        for base, target in ((self.seed, "windows-amd64"), (self.updater, "linux-arm64")):
            keep.extend(self.cache(base, key, target, complete=key != 4) for key in (2, 3, 4))
        # A cache that is the previous complete version for a different architecture is retained.
        keep.append(self.cache(self.seed, 1, "windows-arm64"))
        obsolete.remove(keep[-1])
        for path in (self.seed / "foreign" / "marker", self.root / "dist/_history/backup.zip",
                     self.root / "build/work/active", self.root / "build/toolchain/marker"):
            path.parent.mkdir(parents=True, exist_ok=True); path.write_bytes(b"keep"); keep.append(path)
        self.assertEqual(self.clean(), obsolete)
        self.assertTrue(all(p.exists() for p in obsolete))
        self.assertEqual(self.clean(True), obsolete)
        self.assertTrue(all(not p.exists() and (self.backup / p.relative_to(self.root)).is_dir() for p in obsolete))
        self.assertTrue(all(p.exists() for p in keep))
        self.assertEqual(self.clean(), set())

    def test_rejects_existing_or_in_tree_destination(self):
        self.root.mkdir()
        for destination in (self.root.parent, self.root, self.root/"backups"):
            with self.assertRaisesRegex(ValueError, "outside"):
                cleaner.clean(destination, self.root)

    def test_unsafe_build_root_refuses_cleanup(self):
        old = self.cache(self.updater, 1, "windows-amd64")
        self.cache(self.updater, 2, "windows-amd64")
        self.cache(self.updater, 3, "windows-amd64")
        regular = cleaner.regular
        with patch.object(cleaner, "regular", side_effect=lambda path: path != self.root / "build" and regular(path)):
            with self.assertRaisesRegex(ValueError, "Unexpected build directory"):
                self.clean(True)
        self.assertTrue(old.exists())

    def test_symlink_or_junction_not_followed(self):
        old = self.cache(self.updater, 1, "windows-amd64")
        self.cache(self.updater, 2, "windows-amd64")
        self.cache(self.updater, 3, "windows-amd64")
        outside = self.root / "outside"; outside.mkdir()
        marker = outside / "keep"; marker.write_bytes(b"safe")
        try:
            (old / "foreign").symlink_to(outside, target_is_directory=True)
        except (OSError, NotImplementedError):
            self.skipTest("directory symlinks are unavailable without privilege")
        self.assertEqual(self.clean(True), set())
        self.assertEqual(marker.read_bytes(), b"safe")
        self.assertTrue(old.exists())


if __name__ == "__main__":
    unittest.main()
