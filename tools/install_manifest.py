"""Sign/verify the complete initial-install release (all seven platform assets).

Run signing only after collecting the tested package artifacts from both build
hosts. Verification requires a public key obtained independently of the files.
"""
import argparse
import json
from pathlib import Path
import re
import sys
import tempfile
import os

if not __package__:
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from tools.build_support import digest, version_tuple
from tools.package import product_groups
from tools.core_sign import sign, verify_signature

REPO="AISYLE5/TailNova"


def asset_names(version):
    version_tuple(version)
    return set(sum(product_groups(version).values(),[]))


def asset(path):
    if not path.is_file() or path.stat().st_size<=0:
        raise ValueError(f"Missing or empty installer: {path.name}")
    return {"size":path.stat().st_size,"sha256":digest(path)}


def create(directory,version):
    names=asset_names(version)
    manifest={"schema":1,"repo":REPO,"version":version,"assets":{n:asset(directory/n) for n in sorted(names)}}
    # Never replace a signed manifest with unsigned bytes if signing fails.
    with tempfile.NamedTemporaryFile(dir=directory,delete=False) as temp:
        path=Path(temp.name);temp.write((json.dumps(manifest,indent=2)+"\n").encode())
    try:
        sign(path,"installers")
        final=directory/f"TailNova-{version}-installers.json"
        os.replace(path,final)
        return final
    finally:
        path.unlink(missing_ok=True)


def verify(manifest_path,key,paths):
    data=json.loads(manifest_path.read_text("utf-8"))
    if set(data)!={"schema","repo","version","assets","signature"} or data["schema"]!=1 or data["repo"]!=REPO or set(data["assets"])!=asset_names(data["version"]):
        raise ValueError("Invalid initial-install manifest")
    for entry in data["assets"].values():
        if set(entry)!={"size","sha256"} or type(entry["size"]) is not int or entry["size"]<=0 or not re.fullmatch(r"[a-f0-9]{64}",entry["sha256"]):
            raise ValueError("Invalid installer digest entry")
    verify_signature(data,"installers",key)
    names=set()
    for path in paths:
        if path.name in names or data["assets"].get(path.name)!=asset(path):
            raise ValueError(f"Installer does not match the signed release: {path.name}")
        names.add(path.name)
    if not names:
        raise ValueError("Provide at least one installer to verify")
    return data["version"]


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest="command",required=True)
    make=sub.add_parser("sign");make.add_argument("directory",type=Path);make.add_argument("version")
    check=sub.add_parser("verify");check.add_argument("manifest",type=Path);check.add_argument("--public-key",required=True);check.add_argument("files",type=Path,nargs="+")
    a=parser.parse_args()
    if a.command=="sign":
        from tools.release import check_installers
        if os.getenv("TAILNOVA_RELEASE_BUILD") != "1":
            parser.error("Set TAILNOVA_RELEASE_BUILD=1 before signing installers")
        check_installers(a.directory.resolve(), a.version)
        print(create(a.directory,a.version))
    else:print("PASS signed TailNova installer release",verify(a.manifest,a.public_key,a.files))
