"""Prepare core-only assets locally. Does not commit, contact GitHub, or publish."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import zipfile
if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.desktop.core import prepare, names
from tools.build_support import digest, digest_stream, version_tuple

TARGETS = (("windows","amd64"),("windows","arm64"),("linux","amd64"),("linux","arm64"))
REPO = "AISYLE5/TailNova"
RELEASE_LIMIT = 192 << 20  # desktop/updater limit
SEED_LIMIT = 64 << 10
def revision(n):
    if not 1<=n<=999999: raise ValueError("invalid core revision")
    return n
def key(system, arch): return f"{system}-{arch}"
def asset(system, arch): return "tailnova-core-"+key(system,arch)+".zip"
def build(system,arch,rev,out):
    revision(rev)
    seed=prepare(system,arch); meta=json.loads((seed/"seed.json").read_text("utf8")); meta["revision"]=rev
    version_tuple(meta["lock"]["version"]); out.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(out/asset(system,arch),"w",zipfile.ZIP_DEFLATED,compresslevel=6) as z:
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
    print(out/asset(system,arch))
def feed(version,rev,out):
    version_tuple(version);revision(rev); assets={}
    for system,arch in TARGETS:
        p=out/asset(system,arch)
        with zipfile.ZipFile(p) as z:
            want=names(system)
            if sorted(z.namelist())!=sorted(want+["seed.json"]):raise ValueError(f"{p}: incorrect file set")
            if (z.getinfo("seed.json").file_size > SEED_LIMIT or
                    sum(i.file_size for i in z.infolist()) > RELEASE_LIMIT or p.stat().st_size > RELEASE_LIMIT):
                raise ValueError(f"{p}: core release exceeds updater limits")
            s=json.loads(z.read("seed.json"))
            if s["lock"]["version"]!=version or s["revision"]!=rev or s["target"]!=[system,arch]:raise ValueError(f"{p}: inconsistent release or target")
            sums = {}
            for n in want:
                with z.open(n) as stream:
                    sums[n] = digest_stream(stream)
            if sums != s["sha256"]:raise ValueError(f"{p}: invalid seed")
        assets[key(system,arch)]={"size":p.stat().st_size,"sha256":digest(p)}
    d={"schema":1,"status":"published","repo":REPO,"version":version,"revision":rev,"assets":assets}
    (out/"desktop-core-update.json").write_text(json.dumps(d,indent=2)+"\n","utf-8")
if __name__=="__main__":
    p=argparse.ArgumentParser(); s=p.add_subparsers(dest="cmd",required=True)
    b=s.add_parser("build"); b.add_argument("system");b.add_argument("arch");b.add_argument("revision",type=int);b.add_argument("out",type=Path)
    f=s.add_parser("feed");f.add_argument("version");f.add_argument("revision",type=int);f.add_argument("out",type=Path)
    a=p.parse_args()
    if a.cmd=="build":build(a.system,a.arch,a.revision,a.out)
    else:feed(a.version,a.revision,a.out)
