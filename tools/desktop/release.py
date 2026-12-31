"""Prepare core-only assets locally. Does not commit, contact GitHub, or publish."""
import argparse
import json
import re
import os
from pathlib import Path
import shutil
import sys
import zipfile
if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.desktop.core import prepare, names, CORE_PROTOCOL, CORE_REVISION
from tools.core_release import check_assets
from tools.core_sign import public_key, verify_signature
from tools.build_support import digest, digest_stream, version_tuple

TARGETS = (("windows","amd64"),("windows","arm64"),("linux","amd64"),("linux","arm64"))
REPO = "AISYLE5/TailNova"
RELEASE_LIMIT = 192 << 20  # desktop/updater limit
SEED_LIMIT = 64 << 10
def revision(n):
    if not 1<=n<=999999: raise ValueError("invalid core revision")
    return n
def key(system, arch): return f"{system}-{arch}"
def asset(system, arch, version, rev):
    version_tuple(version); revision(rev)
    return f"tailnova-core-{key(system,arch)}-v{version}-r{rev}.zip"
def manifest_asset(version, rev):
    version_tuple(version); revision(rev)
    return f"desktop-core-v{version}-r{rev}.json"
def published_identity(public):
    if not isinstance(public, dict) or type(public.get("schema")) is not int or public["schema"] != 1 or public.get("repo") != REPO:
        raise ValueError("Invalid public desktop core feed identity")
    if public.get("status") == "unpublished":
        return None
    if (public.get("status") != "published" or type(public.get("protocol")) is not int
            or public["protocol"] != CORE_PROTOCOL or type(public.get("revision")) is not int):
        raise ValueError("Invalid public desktop core release")
    assets = public.get("assets")
    if not isinstance(assets, dict) or set(assets) != {key(*target) for target in TARGETS}:
        raise ValueError("Incomplete public desktop core assets")
    for item in assets.values():
        if (not isinstance(item, dict) or type(item.get("size")) is not int
                or not 0 < item["size"] <= RELEASE_LIMIT
                or not isinstance(item.get("sha256"), str) or not re.fullmatch(r"[a-f0-9]{64}", item["sha256"])):
            raise ValueError("Invalid public desktop core asset")
    return (version_tuple(public["version"]), revision(public["revision"]))

def needs_candidate(version, rev, public):
    requested = (version_tuple(version), revision(rev))
    current = published_identity(public)
    return current is None or requested > current

def needs_upstream_candidate(upstream, locked, public, rev=CORE_REVISION):
    # Never downgrade the reviewed build lock. A previously unpublished
    # release of the currently locked version still needs publication.
    current = version_tuple(locked)
    available = needs_candidate(upstream, rev, public)
    return available and version_tuple(upstream) >= current

def pointer(candidate_path, public_path, advance=False):
    candidate = json.loads(candidate_path.read_text("utf8"))
    if published_identity(candidate) is None:
        raise ValueError("Candidate is not a compatible release")
    public = json.loads(public_path.read_text("utf8"))
    needed = needs_candidate(candidate["version"], candidate["revision"], public)
    if needed and advance:
        if os.environ.get("TAILNOVA_RELEASE_BUILD") == "1":
            if not candidate.get("signature"):
                raise ValueError("Refusing unsigned release feed")
            verify_signature(candidate, "desktop", public_key(required=True))
        public_path.write_bytes(candidate_path.read_bytes())
    return "newer" if needed else "covered"

def check_release(candidate_path, remote, stage):
    candidate = json.loads(candidate_path.read_text("utf8"))
    if published_identity(candidate) is None:
        raise ValueError("Invalid release candidate")
    version, rev = candidate["version"], candidate["revision"]
    expected = {asset(*target, version, rev): candidate["assets"][key(*target)] for target in TARGETS}
    expected[manifest_asset(version, rev)] = {"size": candidate_path.stat().st_size, "sha256": digest(candidate_path)}
    return check_assets(remote, expected, stage)

def build(system,arch,rev,out):
    revision(rev)
    if rev < CORE_REVISION: raise ValueError("Revision predates the packaged protocol")
    seed=prepare(system,arch); meta=json.loads((seed/"seed.json").read_text("utf8")); meta["revision"]=rev
    version_tuple(meta["lock"]["version"]); out.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(out/asset(system,arch,meta["lock"]["version"],rev),"w",zipfile.ZIP_DEFLATED,compresslevel=6) as z:
        for n in [*names(system),"seed.json"]:
            info=zipfile.ZipInfo(n,(2020,1,1,0,0,0));info.create_system=3
            info.external_attr=(0o100755 if n.startswith("tailscale") else 0o100644)<<16
            info.compress_type=zipfile.ZIP_DEFLATED
            if n == "seed.json":
                z.writestr(info, (json.dumps(meta, sort_keys=True) + "\n").encode())
            else:
                info.file_size = (seed / n).stat().st_size
                with (seed / n).open("rb") as src, z.open(info, "w") as dst:
                    shutil.copyfileobj(src, dst, 1 << 20)
    print(out/asset(system,arch,meta["lock"]["version"],rev))
def archive_metadata(version,rev,out):
    version_tuple(version);revision(rev); assets={}
    for system,arch in TARGETS:
        p=out/asset(system,arch,version,rev)
        with zipfile.ZipFile(p) as z:
            want=names(system)
            if sorted(z.namelist())!=sorted(want+["seed.json"]):raise ValueError(f"{p}: incorrect file set")
            if (z.getinfo("seed.json").file_size > SEED_LIMIT or
                    sum(i.file_size for i in z.infolist()) > RELEASE_LIMIT or p.stat().st_size > RELEASE_LIMIT):
                raise ValueError(f"{p}: core release exceeds updater limits")
            s=json.loads(z.read("seed.json"))
            if type(s.get("protocol")) is not int or s["protocol"]!=CORE_PROTOCOL or s["lock"]["version"]!=version or s["revision"]!=rev or s["target"]!=[system,arch]:raise ValueError(f"{p}: inconsistent release or target")
            sums = {}
            for n in want:
                with z.open(n) as stream:
                    sums[n] = digest_stream(stream)
            if sums != s["sha256"]:raise ValueError(f"{p}: invalid seed")
        assets[key(system,arch)]={"size":p.stat().st_size,"sha256":digest(p)}
    return {"schema":1,"protocol":CORE_PROTOCOL,"status":"published","repo":REPO,"version":version,"revision":rev,"assets":assets}

def feed(version,rev,out):
    d=archive_metadata(version,rev,out)
    (out/"desktop-core-update.json").write_text(json.dumps(d,indent=2)+"\n","utf-8")
if __name__=="__main__":
    p=argparse.ArgumentParser(); s=p.add_subparsers(dest="cmd",required=True)
    b=s.add_parser("build"); b.add_argument("system");b.add_argument("arch");b.add_argument("revision",type=int);b.add_argument("out",type=Path)
    f=s.add_parser("feed");f.add_argument("version");f.add_argument("revision",type=int);f.add_argument("out",type=Path)
    c=s.add_parser("pointer"); c.add_argument("stage",choices=("plan","advance")); c.add_argument("candidate",type=Path); c.add_argument("public",type=Path)
    r=s.add_parser("check-release"); r.add_argument("stage",choices=("missing","complete","published")); r.add_argument("candidate",type=Path); r.add_argument("remote",type=Path)
    a=p.parse_args()
    if a.cmd=="build":build(a.system,a.arch,a.revision,a.out)
    elif a.cmd=="feed":feed(a.version,a.revision,a.out)
    elif a.cmd=="pointer":print(pointer(a.candidate,a.public,a.stage=="advance"))
    else:
        for name in check_release(a.candidate,json.loads(a.remote.read_text("utf8")),a.stage):print(name)
