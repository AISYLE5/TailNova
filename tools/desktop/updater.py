"""Build the stable core updater/launcher (standard library only)."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.build_support import ROOT, go_tool
from tools.core_sign import public_key
def cache_identity():
    src = ROOT/"desktop/updater"
    h = hashlib.sha256(public_key().encode())
    for p in sorted([src/"go.mod",*src.rglob("*.go")]):
        if not p.name.endswith("_test.go"):
            h.update(p.relative_to(src).as_posix().encode()+b"\0"); h.update(p.read_bytes().replace(b"\r\n",b"\n"))
    return h.hexdigest()[:16]

def prepare(system, arch):
    if (system,arch) not in {("linux","amd64"),("linux","arm64"),("windows","amd64"),("windows","arm64")}:
        raise ValueError("unsupported update target")
    src = ROOT/"desktop/updater"
    dest = ROOT/"build/core-updater"/cache_identity()/(system+"-"+arch)/("tailnova.exe" if system=="windows" else "tailnova-update")
    if dest.is_file(): return dest
    env=dict(os.environ, GOOS=system, GOARCH=arch, CGO_ENABLED="0", GOWORK="off",GOFLAGS="",GOTOOLCHAIN="local")
    go=go_tool()
    dest.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as t:
        p=Path(t)/dest.name
        subprocess.run([go,"build","-mod=readonly","-trimpath","-buildvcs=false","-ldflags=-s -w -X main.releasePublicKey="+public_key(),"-o",p,"."],cwd=src,env=env,check=True)
        os.replace(p,dest)
    return dest

if __name__=="__main__": print(prepare(*sys.argv[1:]))
