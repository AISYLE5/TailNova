# SPDX-License-Identifier: BSD-3-Clause
"""Add the Android-only control plane to a freshly ported upstream tree."""
from pathlib import Path
import shutil
import sys

here = Path(__file__).resolve().parent
root = Path(sys.argv[1])
dest = root / "feature/tailnova"
dest.mkdir(parents=True, exist_ok=True)
for path in (here / "bridge").glob("*.go"):
    shutil.copyfile(path, dest / path.name)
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

drop = root / "feature/taildrop"
shutil.copyfile(here / "overlay/taildrop/delivery_android.go", drop / "delivery_android.go")
send = drop / "send.go"
source = send.read_text("utf-8")
marker = "m.totalReceived.Add(1)"
if source.count(marker) != 1:
    raise RuntimeError("upstream Taildrop completion changed")
if "notifyPrivateDelivery()" not in source:
    source = source.replace(marker, marker + "\n\tif !m.opts.DirectFileMode {\n\t\tnotifyPrivateDelivery()\n\t}")
send.write_text(source, encoding="utf-8", newline="\n")
