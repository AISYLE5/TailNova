# SPDX-License-Identifier: BSD-3-Clause
"""Add the Android-only control plane to a freshly ported upstream tree."""
from pathlib import Path
import shutil
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[2]))
from tools.core_overlay import overlay_files
root = Path(sys.argv[1])
dest = root / "feature/tailnova"
dest.mkdir(parents=True, exist_ok=True)
for path in (here / "bridge").glob("*.go"):
    source = path.read_text("utf-8").replace("tailnova.local/daemon/route", "tailscale.com/tnandroidroute")
    (dest / path.name).write_text(source, encoding="utf-8", newline="\n")
android_route = root / "tnandroidroute"
android_route.mkdir(parents=True, exist_ok=True)
for path in (here / "route").glob("*.go"):
    shutil.copyfile(path, android_route / path.name)
shutil.copyfile(here / "overlay/tailnova_router.go", root / "wgengine/router/osrouter/tailnova_router.go")
# Same compact capability/identity contract and file request guard as desktop.
shared = here.parents[1] / "common/core"
state = root / "tnstate"
state.mkdir(parents=True, exist_ok=True)
for name in ("state.go","state_test.go"):
    shutil.copyfile(shared/name, state/name)
shutil.copyfile(shared/"taildrop-binding.go",root/"feature/taildrop/tailnova_binding.go")
shutil.copyfile(shared/"taildrop-binding_test.go",root/"feature/taildrop/tailnova_binding_test.go")
for name, target in (
    ("session.go", "ipn/ipnlocal/tailnova_session.go"),
    ("session_test.go", "ipn/ipnlocal/tailnova_session_test.go"),
    ("preferences.go", "ipn/ipnlocal/tailnova_preferences.go"),
    ("preferences-api.go", "ipn/localapi/tailnova_preferences.go"),
    ("app.go", "hostinfo/tailnova_app.go"),
    ("inbox.go", "feature/taildrop/tailnova_inbox.go"),
    ("inbox-unix.go", "feature/taildrop/tailnova_inbox_unix.go"),
    ("inbox-windows.go", "feature/taildrop/tailnova_inbox_windows.go"),
    ("inbox-test.go", "feature/taildrop/tailnova_inbox_test.go"),
):
    shutil.copyfile(shared/name,root/target)
shutil.copyfile(here/"overlay/session-platform.go",root/"ipn/ipnlocal/tailnova_session_platform.go")
profiles = [shared / name for name in ("state-overlay.json", "session-overlay.json", "route-events-overlay.json")]
profiles.append(here / "overlay/router-android.json")
for name, source in overlay_files(root, profiles).items():
    (root / name).write_text(source, encoding="utf-8", newline="\n")
main = root / "cmd/tailscaled/tailscaled.go"
source = main.read_text("utf-8")
for marker, addition in [
    ('"tailscale.com/ipn/ipnlocal"', 'bridge "tailscale.com/feature/tailnova"\n\t'),
    ("return lb, nil", "bridge.Start(lb)\n\t"),
]:
    if source.count(marker) != 1:
        raise RuntimeError(f"upstream entry changed at {marker}")
    if addition not in source:
        source = source.replace(marker, addition + marker)
if "bridge.Command()" not in source:
    if source.count("func main() {") != 1:
        raise RuntimeError("upstream main changed")
    source = source.replace("func main() {", "func main() {\n\tbridge.Command()")
main.write_text(source, encoding="utf-8", newline="\n")
