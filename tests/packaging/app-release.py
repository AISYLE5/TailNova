"""Exercise manual publication with fake GitHub, git and installer files."""
from contextlib import ExitStack
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools import app_publish as app, install_manifest, release


class AppRelease(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.root = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        self.dist = self.root/"dist"
        self.feeds = self.dist/"feeds"
        self.feeds.mkdir(parents=True)
        (self.root/"feeds").mkdir()
        self.sha = "a"*40
        self.version = "1.2.3"
        self.tag = "v"+self.version
        stack.enter_context(patch.dict(os.environ, dict(GITHUB_ACTIONS="true", GITHUB_EVENT_NAME="workflow_dispatch",
            GITHUB_REF="refs/heads/main", GITHUB_REPOSITORY=app.REPO, GITHUB_SHA=self.sha, PUBLISH_APP="true")))
        stack.enter_context(patch.multiple(app, ROOT=self.root, DIST=self.dist))
        stack.enter_context(patch.object(app, "version_info", return_value=(self.version, "0123")))
        stack.enter_context(patch.object(release, "FEEDS", self.feeds))
        for name, data in release.app_feeds(self.version, "0123").items():
            release.write_json(self.feeds/name, data)
            release.write_json(self.root/"feeds"/name, {"status":"unpublished"})
        self.names = install_manifest.asset_names(self.version) | {
            "TailNova-1.2.3-installers.json", "SHA256SUMS-1.2.3.txt"}
        for name in self.names | {"not-for-upload.txt"}:
            (self.dist/name).write_text(name)
        self.remote = dict(tag_name=self.tag, target_commitish=self.sha, draft=True, prerelease=False, assets=[])
        self.events = []
        self.head = self.sha
        self.refs = []
        self.tag_sha = self.sha
        self.drafts = []
        stack.enter_context(patch.object(app.subprocess, "run", side_effect=self.command))
        stack.enter_context(patch.object(app, "api", side_effect=self.api))
        stack.enter_context(patch.object(app.core_release, "gh", side_effect=self.upload))
        stack.enter_context(patch.object(app.core_release, "get_remote", return_value=self.remote))

    def command(self, args, **kwargs):
        if args[0] == sys.executable:
            self.assertEqual(args[-2:], ["check", "--online"])
            self.events.append("check")
        elif "commit" in args:
            self.assertEqual({Path(p).name for p in args[args.index("--")+1:]},
                             {"android-module-update.json", "desktop-app-update.json"})
            self.events.append("commit")
        else:
            self.assertEqual(args, ["git", "push", "origin", "HEAD:refs/heads/main"])
            self.events.append("push")

    def api(self, path, *args):
        if path == "git/ref/heads/main":
            return {"object":{"sha":self.head}}
        if path == "git/ref/tags/"+self.tag:
            return {"object":{"sha":self.tag_sha}}
        if path == "releases/tags/"+self.tag:
            return self.remote
        if path == "git/matching-refs/tags/"+self.tag:
            return self.refs
        if path == "releases?per_page=100":
            return [self.drafts]
        if path == "releases":
            self.assertIn("draft=true", args)
            self.assertIn("target_commitish="+self.sha, args)
            self.events.append("draft")
            return {"id":12}
        self.assertEqual(path, "releases/12")
        self.assertIn("draft=false", args)
        self.events.append("publish")
        self.remote["draft"] = False
        return self.remote

    def upload(self, *args):
        self.assertEqual(args[:3], ("release", "upload", self.tag))
        self.assertNotIn("--clobber", args)
        paths = [Path(p) for p in args[3:args.index("--repo")]]
        self.assertEqual({p.name for p in paths}, self.names)
        self.events.append("upload")
        for path in paths:
            meta = install_manifest.asset(path)
            self.remote["assets"].append(dict(name=path.name, state="uploaded",
                                              size=meta["size"], digest="sha256:"+meta["sha256"]))

    def test_signed_assets_before_feeds(self):
        app.main()
        self.assertEqual(self.events, ["check", "draft", "upload", "publish", "commit", "push"])
        for path in self.feeds.iterdir():
            self.assertEqual(path.read_bytes(), (self.root/"feeds"/path.name).read_bytes())

    def test_default_and_other_refs_cannot_publish(self):
        for key, value in [("PUBLISH_APP","false"), ("PUBLISH_APP",""), ("GITHUB_EVENT_NAME","push"),
                           ("GITHUB_REF","refs/tags/v1.2.3"), ("GITHUB_REPOSITORY","fork/TailNova")]:
            with self.subTest(key=key), patch.dict(os.environ, {key:value}), self.assertRaises(ValueError):
                app.main()
        self.assertEqual(self.events, [])

    def test_changed_head_or_existing_release(self):
        self.head = "b"*40
        with self.assertRaisesRegex(ValueError, "advanced"):
            app.main()
        self.head = self.sha
        self.refs = [{"ref":"refs/tags/"+self.tag}]
        self.tag_sha = "c"*40
        with self.assertRaisesRegex(ValueError, "existing tag"):
            app.main()
        self.refs = []
        self.drafts = [{"tag_name":self.tag}]
        with self.assertRaisesRegex(ValueError, "already exists"):
            app.main()
        self.assertEqual(self.events, ["check"]*3)

    def test_resume_only_matching_publication(self):
        app.publish(self.version, self.sha)
        self.refs = [{"ref":"refs/tags/"+self.tag}]
        self.events.clear()
        app.main()
        self.assertEqual(self.events, ["check", "commit", "push"])
        self.remote["assets"].pop()
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            app.publish(self.version, self.sha)

    def test_preflight(self):
        with patch.object(release, "ROOT", self.root):
            (self.root/"desktop").mkdir()
            (self.root/"tools").mkdir()
            release.write_json(self.root/"desktop/core-lock.json", {"version":self.version})
            release.write_json(self.root/"tools/core-revisions.json", {"android":2,"desktop":3})
            for system in ("android", "desktop"):
                release.write_json(self.root/f"feeds/{system}-core-update.json", {"status":"unpublished"})
            release.preflight(False)
            with self.assertRaisesRegex(ValueError, "first"):
                release.preflight(True)
            for system, revision in (("android",2),("desktop",3)):
                release.write_json(self.root/f"feeds/{system}-core-update.json",
                                   {"version":self.version, "revision":revision})
            release.preflight(True)
            release.write_json(self.root/"feeds/android-core-update.json", {"version":"1.2.4", "revision":1})
            with self.assertRaisesRegex(ValueError, "mismatch"):
                release.preflight(False)

    def test_failed_upload_never_publishes_or_changes_feeds(self):
        self.remote["assets"].append(dict(name="unexpected"))
        with self.assertRaisesRegex(ValueError, "mismatched"):
            app.main()
        self.assertEqual(self.events, ["check", "draft", "upload"])

    def test_mismatched_digest_rejected(self):
        self.upload("release", "upload", self.tag, *(self.dist/n for n in self.names), "--repo", app.REPO)
        expected = {n:install_manifest.asset(self.dist/n) for n in self.names}
        self.remote["assets"][0]["digest"] = "sha256:"+"0"*64
        with self.assertRaisesRegex(ValueError, "mismatched"):
            app.check_assets(self.remote, self.tag, self.sha, expected, True)

    def test_application_and_android_versions_must_increase(self):
        path = self.root/"feeds/android-module-update.json"
        for version, code in [("1.2.3", 120), ("1.2.2", 123), ("1.2.4", 124)]:
            path.write_text(json.dumps(dict(version=version, versionCode=code)))
            with self.assertRaisesRegex(ValueError, "increase"):
                app.main()
        self.assertEqual(self.events, [])


if __name__ == "__main__":
    unittest.main()
