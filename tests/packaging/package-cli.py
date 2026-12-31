"""Exercise the public packaging CLI and checksum manifests with tiny fixture products."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools import package
from tools.android import package as android


class PackageCLI(unittest.TestCase):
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
            for bad in (valid.replace(b"TailNova-ABI-1", b"TailNova-ABI-4") + b"/main/feeds/android-core-update.json/releases/download/core/",
                        b"not ELF" + valid):
                seed.write_bytes(bad)
                with self.assertRaises(ValueError):
                    android.read_module_core()
            valid += b"/main/feeds/android-core-update.json/releases/download/core/"
            seed.write_bytes(valid)
            notices = (android.ROOT/"LICENSE").read_bytes()+b"Tailscale Inc"
            def stamp(path):
                version = json.loads((android.ROOT/"desktop/core-lock.json").read_text())["version"]
                revision = json.loads((android.ROOT/"tools/core-revisions.json").read_text())["android"]
                record = android.seed.metadata(path.read_bytes(), version, revision, android.seed.inputs())
                Path(str(path)+".json").write_text(json.dumps(record))
                Path(str(path)+".LICENSE").write_bytes(notices)
            with self.assertRaises(FileNotFoundError):
                android.read_module_core()
            stamp(seed)
            self.assertEqual(android.read_module_core(), (valid, notices))
            with patch.object(android.seed, "inputs", return_value="changed"):
                with self.assertRaisesRegex(ValueError, "Stale"):
                    android.read_module_core()
            seed.write_bytes(valid+b"changed")
            with self.assertRaisesRegex(ValueError, "Stale"):
                android.read_module_core()
            override = Path(tmp)/"override"
            with patch.dict(android.os.environ, {"TS_ANDROID_CORE": str(override)}):
                with self.assertRaises(FileNotFoundError):
                    android.read_module_core()
                override.write_bytes(valid+b"override")
                stamp(override)
                self.assertEqual(android.read_module_core(), (valid+b"override", notices))

    def test_application_version_fits_native_resources(self):
        package.validate_app_version("65535.0.0")
        for version in ("01.2.3", "1.2.3.4", "65536.0.0"):
            with self.subTest(version=version), self.assertRaises(ValueError):
                package.product_groups(version)


if __name__ == "__main__":
    unittest.main()
