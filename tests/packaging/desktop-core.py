"""Offline regression tests for seed integrity/architecture; no service installation."""
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.desktop.core import names, verify, verify_windows_pe, writable_module_copy, cache_identity, digest
from tools.desktop import core, release
from tools import core_release
from types import SimpleNamespace
from tools.build_support import version_tuple


class SeedTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.seed = Path(self.tmp.name)
        self.lock = {"version":"test"}
        names_ = names("linux")
        for n in names_:
            data = bytearray(64)
            data[:6] = b"\x7fELF\x02\x01"
            data[18:20] = (62).to_bytes(2, "little")
            (self.seed / n).write_bytes(data)
        self.meta = {"lock":self.lock, "target":["linux","amd64"],
                     "sha256":{n:hashlib.sha256((self.seed/n).read_bytes()).hexdigest() for n in names_}}
        self.save()

    def save(self):
        (self.seed / "seed.json").write_text(json.dumps(self.meta), encoding="utf-8")


    @unittest.skipUnless(os.name == "posix", "Go module cache POSIX permissions")
    def test_cold_module_copy(self):
        cache = self.seed / "module"
        cli = cache / "cmd" / "tailscale" / "cli"
        cli.mkdir(parents=True)
        original = cli / "cli.go"
        original.write_text("original")
        dirs = [cli, *[p for p in cli.parents if p == cache or cache in p.parents]]
        try:
            original.chmod(0o444)
            for d in dirs: d.chmod(0o555)
            private = self.seed / "private"
            writable_module_copy(cache, private)
            copied = private / cli.relative_to(cache)
            self.assertTrue(copied.stat().st_mode & 0o200)
            (copied / "tailnova_account.go").write_text("new")
            (copied / "cli.go").write_text("changed")
            self.assertEqual(original.read_text(), "original")
            self.assertFalse(cli.stat().st_mode & 0o200)
            self.assertFalse((cli / "tailnova_account.go").exists())
        finally:
            for d in reversed(dirs): d.chmod(0o755)

    def test_intact(self):
        verify(self.seed,"linux","amd64",self.lock)

    def test_changed(self):
        (self.seed / "tailscaled").write_bytes(b"wrong")
        with self.assertRaises(ValueError):
            verify(self.seed,"linux","amd64",self.lock)

    def test_wrong_arch(self):
        self.meta["target"][1] = "arm64"
        self.save()
        with self.assertRaises(ValueError):
            verify(self.seed,"linux","arm64",self.lock)

    def test_different_pin(self):
        with self.assertRaises(ValueError):
            verify(self.seed,"linux","amd64",{"version":"other"})

    def test_missing_artifact(self):
        del self.meta["sha256"]["tailscale"]
        self.save()
        with self.assertRaises(ValueError):
            verify(self.seed,"linux","amd64",self.lock)

class WindowsSeedTest(unittest.TestCase):
    def test_drive_helper_is_part_of_windows_seed_identity(self):
        windows, _ = cache_identity("windows")
        linux, _ = cache_identity("linux")
        root = Path(__file__).resolve().parents[2]
        self.assertEqual(windows["driveSHA256"], digest(root / "desktop/windows/core-drive.go"))
        self.assertNotIn("driveSHA256", linux)
        self.assertNotIn("prioritySHA256", windows)

    def test_bypass_is_part_of_both_seed_identities(self):
        root = Path(__file__).resolve().parents[2]
        sources = {"bypassOverlaySHA256": "desktop/common/core-bypass-overlay.json",
                   "bypassSHA256": "desktop/common/core-bypass.go",
                   "bypassRouterSHA256": "desktop/common/core-bypass-router.go"}
        for system in ("windows", "linux"):
            lock, _ = cache_identity(system)
            for field, path in sources.items():
                self.assertEqual(lock[field], digest(root / path))

    def test_conflict_guard_is_part_of_each_seed_identity(self):
        root = Path(__file__).resolve().parents[2]
        for system in ("windows", "linux"):
            lock, _ = cache_identity(system)
            self.assertEqual(lock["conflictGuardSHA256"], digest(root / "desktop" / system / "core-conflict.go"))

    @staticmethod
    def image(machine):
        b=bytearray(256);b[:2]=b"MZ";b[60:64]=(128).to_bytes(4,"little")
        b[128:132]=b"PE\0\0";b[132:134]=machine.to_bytes(2,"little");b[152:154]=b"\x0b\x02";return b
    def test_windows_bitness_and_cpu(self):
        with tempfile.TemporaryDirectory() as t:
            p=Path(t)/"file.exe"
            for arch,machine,other in [("amd64",0x8664,"arm64"),("arm64",0xaa64,"amd64")]:
                data=self.image(machine);p.write_bytes(data);verify_windows_pe(p,arch)
                with self.assertRaises(ValueError):verify_windows_pe(p,other)
                data[152:154]=b"\x0b\x01";p.write_bytes(data)
                with self.assertRaises(ValueError):verify_windows_pe(p,arch)
    def test_arm64_driver_is_not_interchangeable(self):
        with tempfile.TemporaryDirectory() as t:
            root=Path(t);lock={"version":"fixture"};sums={}
            for name in names("windows"):
                p=root/name;p.write_bytes(self.image(0x8664 if name=="wintun.dll" else 0xaa64))
                sums[name]=hashlib.sha256(p.read_bytes()).hexdigest()
            (root/"seed.json").write_text(json.dumps({"target":["windows","arm64"],"sha256":sums,"lock":lock}))
            with self.assertRaisesRegex(ValueError,"wintun.dll"):verify(root,"windows","arm64",lock)


class CoreOverlayTest(unittest.TestCase):
    def test_production_and_regression_apply_exact_order(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t)
            source = root / "source"
            source.mkdir()
            original = source / "base.go"
            original.write_text("before", encoding="utf-8")
            first, second = root / "1.json", root / "2.json"
            first.write_text(json.dumps({"base.go": [["before", "middle", 1]]}), encoding="utf-8")
            second.write_text(json.dumps({"base.go": [["middle", "after", 1]]}), encoding="utf-8")
            injected = root / "injected.go"
            injected.write_bytes(b"private source")
            profiles = [("firstSHA256", first), ("secondSHA256", second)]
            sources = [("sourceSHA256", injected, "tailnova.go")]
            with patch.object(core, "core_inputs", return_value=(profiles, sources)):
                files = core.overlay_files(source, "linux")
                self.assertEqual(files, {"base.go": "after"})
                self.assertEqual(original.read_text("utf-8"), "before")
                core.apply_private_core(source, "linux", files)
                self.assertEqual(original.read_bytes(), b"after")
                self.assertEqual((source / "tailnova.go").read_bytes(), b"private source")
                original.write_text("before before", encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "overlay"):
                    core.apply_private_core(source, "linux")
                self.assertEqual(original.read_text("utf-8"), "before before")
                first.write_text(json.dumps({"../outside.go": [["before", "after", 1]]}), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "path"):
                    core.overlay_files(source, "linux")


class ReleaseArchiveTest(unittest.TestCase):
    def test_streaming_build_and_feed(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t)
            version, rev = "1.2.3", 2
            out = root / "release"
            seeds = {}
            for system, arch in release.TARGETS:
                seed = root / f"{system}-{arch}"
                seed.mkdir()
                hashes = {}
                for name in names(system):
                    # More than one streaming block, with distinct entries.
                    data = (name + ":" + system + ":" + arch).encode() * 100000
                    (seed / name).write_bytes(data)
                    hashes[name] = hashlib.sha256(data).hexdigest()
                (seed / "seed.json").write_text(json.dumps({"lock":{"version":version},
                    "target":[system,arch],"sha256":hashes}), encoding="utf-8")
                seeds[system,arch] = seed
            with patch.object(release, "prepare", side_effect=lambda system,arch: seeds[system,arch]), \
                 patch.object(Path, "read_bytes", side_effect=AssertionError("whole file read")):
                for system, arch in release.TARGETS:
                    release.build(system, arch, rev, out)
            read = zipfile.ZipFile.read
            def only_manifest(archive, name, *args, **kwargs):
                self.assertEqual(name, "seed.json", "large members must be streamed")
                return read(archive, name, *args, **kwargs)
            with patch.object(zipfile.ZipFile, "read", only_manifest):
                release.feed(version, rev, out)
            feed = json.loads((out / "desktop-core-update.json").read_text("utf-8"))
            self.assertEqual(feed["revision"], rev)
            for system, arch in release.TARGETS:
                value = feed["assets"][release.key(system,arch)]
                path = out / release.asset(system,arch,version,rev)
                self.assertEqual(value, {"size":path.stat().st_size,"sha256":digest(path)})
            # CRC and per-member SHA-256 are separate checks: a valid ZIP
            # containing a modified member must still be rejected.
            path = out / release.asset("linux","amd64",version,rev)
            seed = seeds["linux","amd64"]
            with zipfile.ZipFile(path, "w") as archive:
                meta = json.loads((seed/"seed.json").read_text("utf-8"))
                meta["revision"] = rev
                archive.writestr("seed.json", json.dumps(meta))
                for name in names("linux"):
                    archive.writestr(name, b"tampered" if name=="tailscale" else (seed/name).read_bytes())
            with self.assertRaisesRegex(ValueError, "invalid seed"):
                release.feed(version, rev, out)

    def test_skip_only_already_published_desktop_candidate(self):
        public = {"schema":1,"repo":release.REPO,"status":"unpublished"}
        self.assertTrue(release.needs_candidate("1.10.0", 1, public))
        public.update(status="published", version="1.10.0", revision=2,
            assets={release.key(*target):{"size":123, "sha256":"a"*64} for target in release.TARGETS})
        self.assertFalse(release.needs_candidate("1.9.99", 9, public))
        self.assertFalse(release.needs_candidate("1.10.0", 1, public))
        self.assertFalse(release.needs_candidate("1.10.0", 2, public))
        self.assertTrue(release.needs_candidate("1.10.0", 3, public))
        self.assertTrue(release.needs_candidate("1.11.0", 1, public))
        for malformed in (dict(public, repo="wrong/repo"), dict(public, revision=True),
                          dict(public, assets={}), dict(public, status="unknown")):
            with self.assertRaises(ValueError):
                release.needs_candidate("1.10.0", 1, malformed)

    def test_scheduled_candidate_only_for_new_public_release(self):
        public = {"schema":1,"repo":release.REPO,"status":"unpublished"}
        self.assertFalse(release.needs_upstream_candidate("1.9.99", "1.10.0", public))
        self.assertTrue(release.needs_upstream_candidate("1.10.0", "1.10.0", public))
        self.assertTrue(release.needs_upstream_candidate("1.11.0", "1.10.0", public))
        public.update(status="published", version="1.11.0", revision=1,
            assets={release.key(*target):{"size":123, "sha256":"a"*64} for target in release.TARGETS})
        self.assertFalse(release.needs_upstream_candidate("1.11.0", "1.10.0", public))
        self.assertTrue(release.needs_upstream_candidate("1.12.0", "1.10.0", public))
        with self.assertRaises(ValueError):
            release.needs_upstream_candidate("1.10.0", "1.10.0", dict(public, repo="wrong/repo"))

    def test_publication_pointer_and_remote_asset_checks(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t)
            candidate_path = root / "desktop-core-update.json"
            public_path = root / "public.json"
            candidate = {"schema":1,"repo":release.REPO,"status":"published","version":"1.11.0","revision":1,
                "assets":{release.key(*target):{"size":123,"sha256":"a"*64} for target in release.TARGETS}}
            candidate_path.write_text(json.dumps(candidate), encoding="utf8")
            public_path.write_text(json.dumps({"schema":1,"repo":release.REPO,"status":"unpublished"}), encoding="utf8")
            before = public_path.read_bytes()
            self.assertEqual(release.pointer(candidate_path, public_path), "newer")
            self.assertEqual(public_path.read_bytes(), before)
            remote = {"tag_name":"core","draft":True,"prerelease":True,"assets":[]}
            expected = {release.asset(*target, candidate["version"], candidate["revision"]): candidate["assets"][release.key(*target)] for target in release.TARGETS}
            expected[release.manifest_asset(candidate["version"], candidate["revision"])] = {"size":candidate_path.stat().st_size,"sha256":digest(candidate_path)}
            self.assertEqual(set(release.check_release(candidate_path, remote, "missing")), set(expected))
            with self.assertRaises(ValueError):
                release.check_release(candidate_path, remote, "complete")
            remote["assets"] = [{"name":n,"size":v["size"],"digest":"sha256:"+v["sha256"],"state":"uploaded"} for n,v in expected.items()]
            self.assertEqual(release.check_release(candidate_path, remote, "complete"), [])
            with self.assertRaises(ValueError):
                release.check_release(candidate_path, remote, "published")
            remote["draft"] = False
            self.assertEqual(release.check_release(candidate_path, remote, "published"), [])
            history = {"name":"tailscale_1.2.3_arm64.tgz","size":18,"digest":"sha256:"+"b"*64,"state":"uploaded"}
            self.assertEqual(release.check_release(candidate_path, dict(remote, assets=remote["assets"]+[history]), "published"), [])
            with self.assertRaisesRegex(ValueError, "identity differs"):
                release.check_release(candidate_path, dict(remote, prerelease=False), "published")
            broken = dict(remote, assets=remote["assets"][:-1])
            self.assertEqual(release.check_release(candidate_path, broken, "missing"), [remote["assets"][-1]["name"]])
            with self.assertRaises(ValueError):
                release.check_release(candidate_path, broken, "published")
            broken = dict(remote, assets=[dict(remote["assets"][0],digest="sha256:"+"0"*64)]+remote["assets"][1:])
            with self.assertRaisesRegex(ValueError,"never overwrite"):
                release.check_release(candidate_path, broken, "published")
            self.assertEqual(release.pointer(candidate_path, public_path, advance=True), "newer")
            self.assertEqual(public_path.read_bytes(), candidate_path.read_bytes())
            previous = public_path.read_bytes()
            candidate["version"] = "1.10.0"
            candidate_path.write_text(json.dumps(candidate), encoding="utf8")
            self.assertEqual(release.pointer(candidate_path, public_path, advance=True), "covered")
            self.assertEqual(public_path.read_bytes(), previous)

    def test_shared_core_release_reuses_tag_and_keeps_history(self):
        with tempfile.TemporaryDirectory() as t:
            root=Path(t)
            android=root/"tailscale_1.2.3_arm64.tgz"
            desktop=root/"tailnova-core-windows-amd64-v1.2.3-r1.zip"
            newer=root/"tailscale_1.2.4_arm64.tgz"
            for path in (android,desktop,newer): path.write_bytes(path.name.encode())
            remote={"tag_name":"core","draft":True,"prerelease":True,"immutable":False,"assets":[]}
            created=False
            calls=[]
            def fake_gh(*args, capture=False, check=True):
                nonlocal created
                calls.append(args)
                if args[:2]==("release","view"):
                    return SimpleNamespace(returncode=0 if created else 1, stdout="123" if created else "")
                if args[:2]==("release","create"):
                    self.assertFalse(created)
                    self.assertEqual(args[2],"core")
                    self.assertIn("--draft",args);self.assertIn("--prerelease",args);self.assertIn("--latest=false",args)
                    created=True
                elif args[:2]==("release","upload"):
                    self.assertEqual(args[2],"core");self.assertNotIn("--clobber",args)
                    for raw in args[3:]:
                        path=Path(raw)
                        self.assertNotIn(path.name,[item["name"] for item in remote["assets"]])
                        remote["assets"].append({"name":path.name,"size":path.stat().st_size,"digest":"sha256:"+digest(path),"state":"uploaded"})
                elif args[:2]==("release","edit"):
                    self.assertIn("--prerelease=true",args);self.assertIn("--latest=false",args)
                    remote["draft"]=False
                elif args[0]=="api":
                    if args[1].endswith("/assets?per_page=100"):
                        self.assertIn("--paginate",args);self.assertIn("--slurp",args)
                        return SimpleNamespace(stdout=json.dumps([remote["assets"][:1],remote["assets"][1:]]))
                    return SimpleNamespace(stdout=json.dumps(remote))
                else: self.fail(args)
                return SimpleNamespace(returncode=0, stdout="")
            report=root/"report.json"
            with patch.dict(os.environ,{"GITHUB_REPOSITORY":release.REPO,"GITHUB_SHA":"a"*40}), patch.object(core_release,"gh",side_effect=fake_gh):
                core_release.publish([android],report)
                core_release.publish([desktop],report)
                core_release.publish([newer],report)
                core_release.publish([desktop],report) # retry must not reupload
                self.assertEqual(len(remote["assets"]),3)
                self.assertEqual(sum(c[:2]==("release","create") for c in calls),1)
                self.assertEqual(sum(c[:2]==("release","upload") for c in calls),3)
                self.assertEqual(sum(c[:2]==("release","edit") for c in calls),1)
                self.assertFalse(json.loads(report.read_text())["draft"])
                desktop.write_bytes(b"changed")
                with self.assertRaisesRegex(ValueError,"never overwrite"):
                    core_release.publish([desktop],report)
            self.assertEqual(len(remote["assets"]),3)
            with self.assertRaisesRegex(ValueError,"must permit"):
                core_release.check_assets(dict(remote,immutable=True),{},"published")

    def test_stable_versions_match_updater(self):
        self.assertEqual(version_tuple("1.106.7"), (1,106,7))
        for value in ("", "1.2", "01.2.3", "1.2.3.4", "1.2.3-preview", "1234567.0.0"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                version_tuple(value)


if __name__ == "__main__":
    unittest.main()
