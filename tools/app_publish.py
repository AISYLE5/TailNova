"""Publish a verified app candidate from the protected manual Actions job only."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from tools import core_release, install_manifest, release
from tools.build_support import ROOT, version_tuple
from tools.package import DIST, version_info

REPO = release.REPO
API = f"repos/{REPO}"


def api(path, *args):
    return json.loads(core_release.gh("api", f"{API}/{path}", *args, capture=True).stdout)


def require_dispatch():
    required = {"GITHUB_ACTIONS": "true", "GITHUB_EVENT_NAME": "workflow_dispatch",
                "GITHUB_REPOSITORY": REPO, "GITHUB_REF": "refs/heads/main", "PUBLISH_APP": "true"}
    if any(os.getenv(k) != v for k, v in required.items()):
        raise ValueError("Only an explicit main app-release dispatch may publish")
    sha = os.environ["GITHUB_SHA"]
    if not re.fullmatch("[0-9a-f]{40}", sha):
        raise ValueError("Missing dispatch commit")
    return sha


def require_head(sha):
    if api("git/ref/heads/main")["object"]["sha"] != sha:
        raise ValueError("main advanced since dispatch. Do not publish stale packages")


def check_versions(version, code):
    for name in release.app_feeds(version, code):
        current = release.feed.read(ROOT/"feeds"/name)
        if current.get("status") == "unpublished":
            continue
        if version_tuple(current["version"]) >= version_tuple(version):
            raise ValueError(f"{name}: application version must increase")
        if name == "android-module-update.json" and int(current["versionCode"]) >= int(code):
            raise ValueError("Android versionCode must increase")


def check_assets(remote, tag, sha, expected, draft):
    if (remote["tag_name"] != tag or remote["target_commitish"] != sha
            or remote["draft"] is not draft or remote["prerelease"] is not False):
        raise ValueError("Unexpected application release identity or state")
    found = set()
    for asset in remote["assets"]:
        name = asset["name"]
        if (name in found or name not in expected or asset["state"] != "uploaded"
                or asset["size"] != expected[name]["size"]
                or asset.get("digest") != "sha256:" + expected[name]["sha256"]):
            raise ValueError(f"Unexpected or mismatched release asset: {name}")
        found.add(name)
    if found != set(expected):
        raise ValueError("Incomplete application release")


def publish(version, sha):
    tag = "v" + version
    names = sorted(install_manifest.asset_names(version)) + [
        f"TailNova-{version}-installers.json", f"SHA256SUMS-{version}.txt"]
    expected = {name: install_manifest.asset(DIST/name) for name in names}
    require_head(sha)
    refs = api("git/matching-refs/tags/" + tag)
    if any(ref["ref"] == "refs/tags/" + tag for ref in refs):
        # A failed feed push can be retried with the original signed artifact.
        # Never rewrite a tag, release or uploaded asset.
        if api("git/ref/tags/" + tag)["object"]["sha"] != sha:
            raise ValueError(f"Refusing to replace existing tag {tag}")
        remote = api("releases/tags/" + tag)
        check_assets(remote, tag, sha, expected, False)
        print(f"Verified existing {tag}. Resume application feeds only.")
        return
    # Never reuse another run's draft or overwrite a previously uploaded asset.
    pages = api("releases?per_page=100", "--paginate", "--slurp")
    if any(item["tag_name"] == tag for page in pages for item in page):
        raise ValueError(f"Release or draft {tag} already exists")
    draft = api("releases", "--method", "POST", "-f", "tag_name="+tag, "-f", "target_commitish="+sha,
                "-f", "name=TailNova "+version, "-F", "draft=true", "-F", "prerelease=false",
                "-F", "generate_release_notes=true")
    ident = draft["id"]
    core_release.gh("release", "upload", tag, *(str(DIST/name) for name in names), "--repo", REPO)
    check_assets(core_release.get_remote(REPO, ident), tag, sha, expected, True)
    require_head(sha)
    api(f"releases/{ident}", "--method", "PATCH", "-F", "draft=false", "-f", "make_latest=true")
    check_assets(core_release.get_remote(REPO, ident), tag, sha, expected, False)
    if api("git/ref/tags/" + tag)["object"]["sha"] != sha:
        raise ValueError("Published tag does not point to the verified commit")
    print(f"Verified {tag} and all {len(names)} published assets")


def main():
    sha = require_dispatch()
    version, code = version_info()
    check_versions(version, code)
    subprocess.run([sys.executable, ROOT/"tools/release.py", "check", "--online"], cwd=ROOT, check=True)
    publish(version, sha)
    # A concurrent branch update must never be overwritten. Only the two
    # application feeds become eligible for a normal fast-forward push.
    require_head(sha)
    paths = []
    for name in release.app_feeds(version, code):
        path = ROOT/"feeds"/name
        shutil.copyfile(release.FEEDS/name, path)
        paths.append(str(path.relative_to(ROOT)))
    subprocess.run(["git", "-c", "user.name=github-actions[bot]", "-c",
                    "user.email=github-actions[bot]@users.noreply.github.com", "commit", "--only",
                    "-m", f"chore(release): 更新应用清单至 v{version}", "--", *paths], cwd=ROOT, check=True)
    subprocess.run(["git", "push", "origin", "HEAD:refs/heads/main"], cwd=ROOT, check=True)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError, subprocess.CalledProcessError) as exc:
        sys.exit(f"FAIL app publication: {exc}")
