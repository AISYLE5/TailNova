"""Run the production Windows supervisor with an isolated worker, not real SCM mutations."""
import json
import os
from pathlib import Path
import shutil
import subprocess as sp

from support import ROOT, diagnostic_directory

go = os.environ.get("GO") or shutil.which("go") or str(ROOT / "build/toolchain/go/bin/go.exe")
lock = json.loads((ROOT / "feeds/desktop-core.json").read_text("utf8"))
arch = "arm64" if "ARM64" in (
    os.environ.get("PROCESSOR_ARCHITECTURE"), os.environ.get("PROCESSOR_ARCHITEW6432")
) else "amd64"
env = dict(os.environ, GOOS="windows", GOARCH=arch, CGO_ENABLED="1" if arch == "amd64" else "0",
           GOFLAGS="", GOWORK="off", GOTOOLCHAIN="local", GOPROXY="off")
module = json.loads(sp.check_output(
    [go, "mod", "download", "-json", "tailscale.com@v" + lock["version"]],
    cwd=ROOT, env=env,
))
assert module["Sum"] == lock["moduleSum"]
with diagnostic_directory("core-handoff-") as t:
    files = [
        shutil.copyfile(src, t / src.name)
        for src in (
            ROOT / "desktop/windows/core-priority.go",
            ROOT / "desktop/windows/core-drive.go",
            Path(__file__).with_name("core-drive-windows_test.go"),
            Path(__file__).with_name("priority-windows_test.go"),
        )
    ]
    race = ["-race"] if arch == "amd64" else []
    sp.run(
        [go, "test", *race, "-mod=readonly", "-count=1", "-timeout=30s", "-v", *files],
        cwd=module["Dir"], env=env, check=True,
    )
