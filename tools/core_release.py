"""Publish verified, immutable-named assets into the single mutable core prerelease."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.build_support import digest

TAG = "core"


def check_assets(remote, expected, stage):
    """Allow other versions/platforms, but verify every requested asset exactly."""
    if remote.get("tag_name") != TAG or type(remote.get("draft")) is not bool or remote.get("prerelease") is not True:
        raise ValueError("Existing core release identity differs from candidate")
    if remote.get("immutable") is True:
        raise ValueError("The permanent core Release must permit adding new versioned assets")
    if stage == "published" and remote["draft"]:
        raise ValueError("Core release is still a draft")
    seen = set()
    for item in remote["assets"]:
        name = item["name"]
        if name in seen:
            raise ValueError(f"Duplicate release asset: {name}")
        seen.add(name)
        if name not in expected:
            continue
        want = expected[name]
        if item.get("state") != "uploaded" or item.get("size") != want["size"] or item.get("digest") != "sha256:" + want["sha256"]:
            raise ValueError(f"Existing core asset differs: {name}; never overwrite a published version")
    missing = sorted(set(expected) - seen)
    if missing and stage != "missing":
        raise ValueError(f"Core release is incomplete: {', '.join(missing)}")
    return missing


def gh(*args, capture=False, check=True):
    return subprocess.run(["gh", *args], check=check, text=True,
                          stdout=subprocess.PIPE if capture else None)


def get_remote(repo, release_id):
    remote = json.loads(gh("api", f"repos/{repo}/releases/{release_id}", capture=True).stdout)
    pages = json.loads(gh("api", f"repos/{repo}/releases/{release_id}/assets?per_page=100",
                          "--paginate", "--slurp", capture=True).stdout)
    remote["assets"] = [item for page in pages for item in page]
    return remote


def publish(paths, report):
    repo = os.environ["GITHUB_REPOSITORY"]
    sha = os.environ["GITHUB_SHA"]
    files = {}
    expected = {}
    for path in paths:
        name = path.name
        if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]*", name) or name in files or not path.is_file():
            raise ValueError(f"Invalid or duplicate core asset: {path}")
        files[name] = path
        expected[name] = {"size": path.stat().st_size, "sha256": digest(path)}
    def view():
        return gh("release", "view", TAG, "--json", "databaseId", "--jq", ".databaseId", capture=True, check=False)
    found = view()
    if found.returncode:
        gh("release", "create", TAG, "--draft", "--prerelease", "--latest=false", "--target", sha,
           "--title", "TailNova cores",
           "--notes", "Independent Android, Windows and Linux core assets. Versioned files are verified before their update feeds advance.")
        found = view()
    ident = found.stdout.strip()
    if found.returncode or not re.fullmatch(r"[1-9][0-9]*", ident):
        raise ValueError("Invalid core release ID")
    remote = get_remote(repo, ident)
    missing = check_assets(remote, expected, "missing")
    if missing:
        gh("release", "upload", TAG, *(str(files[n]) for n in missing))
    remote = get_remote(repo, ident)
    check_assets(remote, expected, "complete")
    if remote["draft"]:
        gh("release", "edit", TAG, "--draft=false", "--prerelease=true", "--latest=false")
    remote = get_remote(repo, ident)
    check_assets(remote, expected, "published")
    if report:
        report.write_text(json.dumps(remote, indent=2) + "\n", encoding="utf8")
    print("PASS shared core release assets: " + ", ".join(sorted(expected)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--report", type=Path)
    parser.add_argument("assets", nargs="+", type=Path)
    args = parser.parse_args()
    publish(args.assets, args.report)
