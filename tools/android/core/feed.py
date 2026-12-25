"""Compare and advance the Android core feed without publishing anything."""
import argparse
import json
from pathlib import Path
import re
import sys
import time

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
from tools.build_support import version_tuple


def read(path):
    with path.open("rb") as stream:
        data = stream.read(16385)
    if len(data) > 16384:
        raise ValueError(f"Oversized feed metadata: {path}")
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f"Duplicate metadata field: {key}")
            result[key] = value
        return result
    result = json.loads(data, object_pairs_hook=unique)
    if not isinstance(result, dict):
        raise ValueError(f"Expected a JSON object: {path}")
    return result


def release_metadata(data):
    version = data["version"]
    version_tuple(version)
    commit = data["gitCommit"]
    if not isinstance(commit, str) or not re.fullmatch(r"[0-9a-f]{40}", commit):
        raise ValueError("Invalid upstream core commit")
    expected = {"version": version, "tag": f"v{version}-android",
                "longVersion": f"{version}-t{commit[:9]}", "gitCommit": commit,
                "assets": {"arm64": f"tailscale_{version}_arm64.tgz"}}
    if any(data.get(key) != value for key, value in expected.items()):
        raise ValueError("Inconsistent core release metadata")
    return expected


def published(path, repo):
    data = read(path)
    if not isinstance(data.get("repo"), str) or data["repo"].casefold() != repo.casefold():
        raise ValueError("Feed belongs to another repository")
    status = data.get("status", "published")
    if status == "unpublished":
        return None
    if status != "published":
        raise ValueError("Invalid core feed status")
    epoch = data.get("publishedAtEpoch")
    if type(epoch) is not int or epoch <= 0:
        raise ValueError("Invalid feed publication time")
    return release_metadata(data)


def compare(version, current):
    proposed = version_tuple(version)
    if current is None:
        return "newer"
    existing = version_tuple(current["version"])
    return "newer" if proposed > existing else "older" if proposed < existing else "same"


def plan(candidate_path, feed_path, repo):
    candidate = release_metadata(read(candidate_path))
    current = published(feed_path, repo)
    state = compare(candidate["version"], current)
    if state == "same" and candidate != current:
        raise ValueError("Published version has different upstream metadata")
    return state, candidate


def advance(candidate_path, feed_path, repo):
    state, candidate = plan(candidate_path, feed_path, repo)
    if state == "newer":
        candidate.update(publishedAtEpoch=int(time.time()), repo=repo)
        feed_path.write_text(json.dumps(candidate, indent=2) + "\n", encoding="utf-8")
    return state


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("compare", "plan", "advance"))
    parser.add_argument("candidate", help="Version for compare; latest.json path otherwise")
    parser.add_argument("feed", type=Path)
    parser.add_argument("repo")
    args = parser.parse_args()
    try:
        if args.command == "compare":
            state = compare(args.candidate, published(args.feed, args.repo))
        elif args.command == "plan":
            state, _ = plan(Path(args.candidate), args.feed, args.repo)
        else:
            state = advance(Path(args.candidate), args.feed, args.repo)
        print(state)
    except (OSError, ValueError, TypeError, KeyError) as exc:
        parser.exit(1, f"FAIL Android core feed: {exc}\n")


if __name__ == "__main__":
    main()
