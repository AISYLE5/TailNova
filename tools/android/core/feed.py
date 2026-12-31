"""Compare and advance the Android core feed without publishing anything."""
import argparse
import json
import os
from pathlib import Path
import re
import sys
import time

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
from tools.build_support import version_tuple
from tools.core_sign import public_key, verify_signature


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
    revision = data.get("revision")
    if type(revision) is not int or not 1<=revision<=999999: raise ValueError("Invalid packaging revision")
    size,sha=data.get("size"),data.get("sha256")
    if type(size) is not int or not 0<size<=64<<20 or not isinstance(sha,str) or not re.fullmatch(r"[a-f0-9]{64}",sha): raise ValueError("Invalid Android core digest or size")
    expected={"version":version,"revision":revision,"size":size,"sha256":sha,"tag":"core", "longVersion":f"{version}-t{commit[:9]}","gitCommit":commit,"assets":{"arm64":f"tailscale_{version}_abi1_r{revision}_arm64.tgz"}}
    if any(data.get(key) != value for key,value in expected.items()): raise ValueError("Inconsistent core release metadata")
    for field in ("signature","repo","publishedAtEpoch"):
        if field in data: expected[field]=data[field]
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


def compare(version,current,revision=1):
    proposed=(version_tuple(version),revision)
    if current is None:return "newer"
    existing=(version_tuple(current["version"]),current["revision"])
    return "newer" if proposed>existing else "older" if proposed<existing else "same"


def plan(candidate_path, feed_path, repo):
    candidate = release_metadata(read(candidate_path))
    current = published(feed_path, repo)
    state = compare(candidate["version"], current,candidate["revision"])
    if current and candidate["version"] == current["version"] and candidate["gitCommit"] != current["gitCommit"]:
        raise ValueError("Published version has different upstream metadata")
    return state, candidate


def advance(candidate_path, feed_path, repo):
    state, candidate = plan(candidate_path, feed_path, repo)
    if state == "newer":
        if "signature" in candidate:
            if candidate.get("repo")!=repo or type(candidate.get("publishedAtEpoch")) is not int or candidate["publishedAtEpoch"]<=0: raise ValueError("Invalid signed candidate")
            if os.environ.get("TAILNOVA_RELEASE_BUILD") == "1":
                verify_signature(candidate, "android", public_key(required=True))
        else:
            if os.environ.get("TAILNOVA_RELEASE_BUILD")=="1": raise ValueError("Refusing unsigned release feed")
            candidate.update(publishedAtEpoch=int(time.time()), repo=repo)
        feed_path.write_text(json.dumps(candidate, indent=2) + "\n", encoding="utf-8")
    return state


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("compare", "plan", "advance", "prepare"))
    parser.add_argument("candidate", help="Version for compare; latest.json path otherwise")
    parser.add_argument("feed", type=Path)
    parser.add_argument("repo")
    parser.add_argument("--revision",type=int,default=1)
    args = parser.parse_args()
    try:
        if args.command == "compare":
            state = compare(args.candidate, published(args.feed, args.repo),args.revision)
        elif args.command == "prepare":
            candidate=release_metadata(read(Path(args.candidate)))
            candidate.update(repo=args.repo,publishedAtEpoch=int(time.time()))
            Path(args.candidate).write_text(json.dumps(candidate,indent=2)+"\n","utf-8")
            state="prepared"
        elif args.command == "plan":
            state, _ = plan(Path(args.candidate), args.feed, args.repo)
        else:
            state = advance(Path(args.candidate), args.feed, args.repo)
        print(state)
    except (OSError, ValueError, TypeError, KeyError) as exc:
        parser.exit(1, f"FAIL Android core feed: {exc}\n")


if __name__ == "__main__":
    main()
