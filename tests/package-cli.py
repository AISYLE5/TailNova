"""Exercise the public packaging CLI and checksum manifests with tiny fixture products."""
import contextlib
import hashlib
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools import package


class PackageCLI(unittest.TestCase):
    def invoke(self, host, argv):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            dist = root / "dist"

            def product(work, name):
                p = work / name
                p.write_bytes(name.encode("ascii"))
                return p

            def desktop(suffix):
                return lambda work, version, arch: product(work, f"{arch}.{suffix}")

            with patch.multiple(package, IS_WINDOWS=host == "windows", BUILD=root / "build", DIST=dist,
                                version_info=lambda: ("1.2.3", "1"),
                                build_apk=lambda work, version, code: product(work, "app.apk"),
                                build_modules=lambda work, version, apk: [product(work, "lite.zip"), product(work, "full.zip")],
                                build_windows=desktop("exe"), build_linux=desktop("deb")), \
                 patch.object(sys, "platform", "win32" if host == "windows" else "linux"), \
                 contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                package.main(argv)

            stage = root / "build/work/packages"
            self.assertTrue(stage.is_dir())
            self.assertEqual(list(stage.iterdir()), [])
            manifest, = dist.glob("SHA256SUMS-*.txt")
            products = {p.name for p in dist.iterdir() if p != manifest}
            expected = {f"{hashlib.sha256((dist / n).read_bytes()).hexdigest()}  {n}" for n in products}
            self.assertEqual(set(manifest.read_text("ascii").splitlines()), expected)
            return products

    def test_products(self):
        for host, suffix in [("windows", "exe"), ("linux", "deb")]:
            mobile = {"app.apk", "lite.zip", "full.zip"}
            desktop = {f"amd64.{suffix}", f"arm64.{suffix}"}
            for argv, expected in [([], mobile | desktop), (["all"], mobile | desktop),
                                   ([host], desktop), (["android"], mobile), (["apk"], {"app.apk"})]:
                with self.subTest(host=host, argv=argv):
                    self.assertEqual(self.invoke(host, argv), expected)

    def test_failed_build_keeps_diagnostics(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with patch.multiple(package, BUILD=root/"build", DIST=root/"dist",
                                version_info=lambda: ("1.2.3", "1")), \
                 patch.object(package, "build_apk", side_effect=RuntimeError("fixture failure")), \
                 contextlib.redirect_stdout(io.StringIO()), self.assertRaises(RuntimeError):
                package.main(["apk"])
            run, = (root/"build/work/packages").iterdir()
            self.assertTrue(run.is_dir() and run.name.startswith("apk-"))
            self.assertFalse((root/"dist").exists())

    def test_invalid_arguments(self):
        for host, other in [("windows", "linux"), ("linux", "windows")]:
            for argv in [[other], ["all", "amd64"], [host, "--arch", "arm64"], ["all", "--subdir", "test"]]:
                with self.subTest(host=host, argv=argv), self.assertRaises(SystemExit) as error:
                    self.invoke(host, argv)
                self.assertEqual(error.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
