"""Exercise the public packaging CLI and checksum manifests with tiny fixture products."""
import contextlib
import hashlib
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools import package
from tools.android import package as android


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
                return lambda work, version, arch: product(work, f"TailNova-{version}-{arch}.{suffix}")

            with patch.multiple(package, IS_WINDOWS=host == "windows", BUILD=root / "build", DIST=dist,
                                version_info=lambda: ("1.2.3", "1"),
                                build_apk=lambda work, version, code: product(work, f"TailNova-{version}.apk"),
                                read_module_core=lambda: b"validated core",
                                build_modules=lambda work, version, apk, core: [product(work, f"TailNova-{version}.zip"), product(work, f"TailNova-{version}-full.zip")],
                                build_windows=desktop("exe"), build_linux=desktop("deb")), \
                 patch.object(sys, "platform", "win32" if host == "windows" else "linux"), \
                 contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                package.main(argv)

            stage = root / "build/work/packages"
            self.assertTrue(stage.is_dir())
            self.assertEqual(list(stage.iterdir()), [])
            products = {p.name for p in dist.iterdir() if p.name.startswith("TailNova-")}
            expected = {f"{hashlib.sha256((dist / n).read_bytes()).hexdigest()}  {n}" for n in products}
            self.assertEqual(set((dist/"SHA256SUMS-1.2.3.txt").read_text("ascii").splitlines()), expected)
            for manifest in dist.glob("SHA256SUMS-1.2.3-*.txt"):
                target=manifest.stem.rsplit("-",1)[-1]
                suffixes={"android":(".apk",".zip"),"windows":(".exe",),"linux":(".deb",),"apk":(".apk",)}[target]
                self.assertEqual(set(manifest.read_text("ascii").splitlines()),{line for line in expected if line.endswith(suffixes)})
            return products

    def test_products(self):
        for host, suffix in [("windows", "exe"), ("linux", "deb")]:
            mobile = {"TailNova-1.2.3.apk", "TailNova-1.2.3.zip", "TailNova-1.2.3-full.zip"}
            desktop = {f"TailNova-1.2.3-amd64.{suffix}", f"TailNova-1.2.3-arm64.{suffix}"}
            for argv, expected in [([], mobile | desktop), (["all"], mobile | desktop),
                                   ([host], desktop), (["android"], mobile), (["apk"], {"TailNova-1.2.3.apk"})]:
                with self.subTest(host=host, argv=argv):
                    self.assertEqual(self.invoke(host, argv), expected)

    def test_cross_platform_republish_updates_every_manifest(self):
        with tempfile.TemporaryDirectory() as tmp, contextlib.redirect_stdout(io.StringIO()):
            root=Path(tmp);dist=root/"dist";version="1.2.3";stem=f"TailNova-{version}"
            android=[f"{stem}.apk",f"{stem}.zip",f"{stem}-full.zip"]
            windows=[f"{stem}-{arch}.exe" for arch in ("amd64","arm64")]
            linux=[f"{stem}-{arch}.deb" for arch in ("amd64","arm64")]
            def publish(seq,names,target):
                work=root/f"build-{seq}";work.mkdir()
                products=[]
                for name in names:
                    p=work/name;p.write_bytes(f"{name}:{seq}".encode());products.append(p)
                package.publish(work,products,version,target,dist)
            publish(1,android,"android");publish(2,windows,"windows");publish(3,linux,"linux")
            publish(4,windows,"windows");publish(5,android[:1],"apk")
            for target,names in {"":android+windows+linux,"-android":android,"-windows":windows,"-linux":linux,"-apk":android[:1]}.items():
                manifest=dist/f"SHA256SUMS-{version}{target}.txt"
                expected={f"{hashlib.sha256((dist/n).read_bytes()).hexdigest()}  {n}" for n in names}
                self.assertEqual(set(manifest.read_text("ascii").splitlines()),expected)
            self.assertTrue((dist/"_history"/"build-4"/windows[0]).is_file())
            self.assertTrue((dist/"_history"/"build-4"/f"SHA256SUMS-{version}.txt").is_file())

    def test_signature_native_access_only_on_supported_java(self):
        java = Path("java")
        flag = "--enable-native-access=ALL-UNNAMED"
        with patch.object(android.subprocess, "run") as probe:
            probe.return_value.returncode = 0
            self.assertEqual(android.signer_java_options(java), [flag])
            probe.assert_called_once_with([str(java), flag, "-version"], capture_output=True)
            probe.reset_mock()
            probe.return_value.returncode = 1
            self.assertEqual(android.signer_java_options(java), [])
            probe.assert_called_once_with([str(java), flag, "-version"], capture_output=True)

    def test_module_core_checked_before_apk(self):
        for target in ("android", "all"):
            with self.subTest(target=target), tempfile.TemporaryDirectory() as tmp, \
                 patch.multiple(package, BUILD=Path(tmp), DIST=Path(tmp)/"dist"), \
                 patch.object(package, "read_module_core", side_effect=ValueError("stale core")), \
                 patch.object(package, "build_apk") as apk, contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaisesRegex(ValueError, "stale core"):
                    package.main([target])
                apk.assert_not_called()

    def test_seed_and_explicit_override(self):
        # ABI-1 alone is insufficient: use the native WebDAV service and network settings only.
        with tempfile.TemporaryDirectory() as tmp, patch.object(android, "BUILD", Path(tmp)), \
             patch.dict(android.os.environ, {"TS_ANDROID_CORE": ""}):
            seed = Path(tmp) / "seed-bin/tailscaled-arm64"
            seed.parent.mkdir()
            header = bytes.fromhex("7f454c460201") + bytes(12) + bytes.fromhex("b700")
            stale = header + b"TailNova-ABI-1"
            valid = (stale + b"tailscale.com/drive/driveimpl.(*FileSystemForLocal).HandleConn"
                     + b"tailscale.com/feature/tailnova.networkDocument")
            seed.write_bytes(valid)
            with self.assertRaisesRegex(ValueError, "android-core-update.json"):
                android.read_module_core()
            valid += b"/main/feeds/android-core-update.json"
            seed.write_bytes(valid)
            with self.assertRaisesRegex(ValueError, "releases/download/core"):
                android.read_module_core()
            valid += b"/releases/download/core/"
            seed.write_bytes(stale)
            with self.assertRaisesRegex(ValueError, "FileSystemForLocal"):
                android.read_module_core()
            seed.write_bytes(valid + b"tailscale.com/feature/tailnova.(*service).taildrive")
            with self.assertRaises(ValueError):
                android.read_module_core()
            for obsolete in (b"TailNova-ABI-5", b"TailNova-ABI-10"):
                seed.write_bytes(valid.replace(b"TailNova-ABI-1", obsolete))
                with self.assertRaisesRegex(ValueError, "TailNova-ABI-1"):
                    android.read_module_core()
            for obsolete in (b"TN1 health", b"TN2 health"):
                seed.write_bytes(valid + obsolete)
                with self.assertRaises(ValueError):
                    android.read_module_core()
            seed.write_bytes(valid)
            self.assertEqual(android.read_module_core(), valid)
            override = Path(tmp)/"override"
            with patch.dict(android.os.environ, {"TS_ANDROID_CORE": str(override)}):
                with self.assertRaises(FileNotFoundError):
                    android.read_module_core()
                override.write_bytes(stale)
                with self.assertRaisesRegex(ValueError, "override"):
                    android.read_module_core()
                override.write_bytes(b"not ELF" + valid)
                with self.assertRaises(ValueError):
                    android.read_module_core()
                override.write_bytes(valid+b"override")
                self.assertEqual(android.read_module_core(), valid+b"override")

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

    def test_application_version_fits_native_resources(self):
        package.validate_app_version("65535.0.0")
        for version in ("01.2.3", "1.2.3.4", "65536.0.0"):
            with self.subTest(version=version), self.assertRaises(ValueError):
                package.product_groups(version)

    def test_invalid_arguments(self):
        for host, other in [("windows", "linux"), ("linux", "windows")]:
            for argv in [[other], ["all", "amd64"], [host, "--arch", "arm64"], ["all", "--subdir", "test"]]:
                with self.subTest(host=host, argv=argv), self.assertRaises(SystemExit) as error:
                    self.invoke(host, argv)
                self.assertEqual(error.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
