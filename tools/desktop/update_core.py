"""Review or update the desktop seed lock. Does not publish, install or restart any service."""
import argparse
import json
import os
from pathlib import Path
import re
import sys
import subprocess
import tempfile

if not __package__:
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.desktop.core import LOCK
from tools.build_support import go_tool, version_tuple


def resolve(version):
    if not re.fullmatch(r"[1-9][0-9]*\.[0-9]+\.[0-9]+", version):
        raise ValueError("Pass a full stable Tailscale version, e.g. 1.106.6")
    go = go_tool()
    env = dict(os.environ, GOWORK="off", GOFLAGS="", GOSUMDB="sum.golang.org",
               GONOSUMDB="", GOPRIVATE="", GOTOOLCHAIN="local")
    with tempfile.TemporaryDirectory() as tmp:
        info = json.loads(subprocess.check_output([go, "mod", "download", "-json", "tailscale.com@v"+version], cwd=tmp, env=env))
    if info["Version"] != "v"+version or not re.fullmatch(r"h1:[A-Za-z0-9+/]{43}=", info["Sum"]):
        raise ValueError("Missing verified module identity")
    src = (Path(info["Dir"])/"tsconst/wintun/wintun.go").read_text("utf-8")
    def field(name, pattern):
        m = re.search(r'^\s*'+name+r'\s*=\s*"('+pattern+r')"\s*$', src, re.M)
        if not m:
            raise ValueError("Upstream Wintun pin layout changed; review the release before updating.")
        return m[1]
    return {"version":version, "moduleSum":info["Sum"], "wintunVersion":field("Version",r"[0-9.]+"),
            "wintunZipSHA256":field("SHA256",r"[a-f0-9]{64}")}


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("version")
    p.add_argument("--write", action="store_true", help="replace the tracked lock after review; otherwise only print")
    a = p.parse_args()
    lock = resolve(a.version)
    data = json.dumps(lock, indent=2)+"\n"
    if a.write:
        old = json.loads(LOCK.read_text("utf-8"))
        if version_tuple(a.version) < version_tuple(old["version"]):
            raise ValueError("Refusing an implicit core downgrade")
        with tempfile.NamedTemporaryFile(dir=LOCK.parent, delete=False) as f:
            f.write(data.encode())
        os.replace(f.name, LOCK)
    print(data, end="")
