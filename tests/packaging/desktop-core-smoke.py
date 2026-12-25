"""Linux DEB inspection; optional private daemon only in a disposable offline VM."""
import argparse
import json
import platform
import re
import sys
from pathlib import Path
import subprocess as sp
import tempfile
import time


sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.desktop.check_deb_layout import check as check_layout


def smoke(deb, vm_daemon=False):
    deb = str(Path(deb).resolve(strict=True))
    check_layout(deb)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        sp.run(["dpkg-deb", "-x", deb, root], check=True)
        core = root / "usr/lib/tailnova/core"
        version = json.loads((core / "seed.json").read_text())["lock"]["version"]
        control = sp.check_output(["dpkg-deb", "-f", deb, "Version"]).decode().strip()
        deps = sp.check_output(["dpkg-deb", "-f", deb, "Depends"], text=True)
        assert all(any(field.strip().startswith(name + " (") for field in deps.split(",")) for name in ("libc6","libgtk-4-1")), deps
        recommends = sp.check_output(["dpkg-deb", "-f", deb, "Recommends"], text=True)
        # Taildrive only exposes the WebDAV address to remote clients. Do not
        # ship old file-manager or mounting dependencies.
        removed = {"nautilus", "python3-nautilus", "python3-gi", "gir1.2-gtk-4.0", "gir1.2-adw-1", "rclone", "fuse3", "davfs2"}
        relationships = re.split(r"[,|]", deps + "," + recommends)
        names = {field.strip().split()[0] for field in relationships if field.strip()}
        assert not names & removed, names & removed
        assert control.endswith("+ts" + version), control
        assert {p.name for p in (root / "usr/bin").iterdir()} == {"tailnova"}
        assert (root / "usr/lib/systemd/system/tailnova-core.service").is_file()
        assert (root / "usr/bin/tailnova").is_file()
        assert "Exec=tailnova gui" in (root/"usr/share/applications/org.aisyle.TailNova.desktop").read_text()
        arch = sp.check_output(["dpkg-deb", "-f", deb, "Architecture"], text=True).strip()
        expected = {"amd64": 62, "arm64": 183}[arch]
        updater = root / "usr/bin/tailnova"
        assert b"/releases/download/core/" in updater.read_bytes(), "stale desktop core update URL"
        for binary in (core / "tailscale", core / "tailscaled", root / "usr/lib/tailnova/TailNova", updater):
            with binary.open("rb") as stream:
                header = stream.read(20)
            assert header[:6] == b"\x7fELF\x02\x01" and int.from_bytes(header[18:20], "little") == expected, binary
        print(f"PASS Debian {arch} package layout, dependency, version and ELF targets")
        if not vm_daemon:
            return
        host = {"x86_64":"amd64", "aarch64":"arm64"}.get(platform.machine())
        if host != arch:
            raise ValueError("Daemon smoke requires a native-architecture disposable VM")
        cli, daemon = core / "tailscale", core / "tailscaled"
        assert version in sp.check_output([cli, "version"]).decode()
        state, sock = root / "state", root / "api.sock"
        state.mkdir(mode=0o700)
        # Userspace TUN exercises the real LocalAPI without altering host routes.
        # Never call 'up' or access the user's state.
        with (root / "log").open("wb") as log:
            proc = sp.Popen([daemon, "--tun=userspace-networking", "--port=0",
                             "--no-logs-no-support", "--socket="+str(sock),
                             "--state="+str(state / "tailscaled.state"), "--statedir="+str(state)],
                            stdout=log, stderr=sp.STDOUT)
            try:
                deadline = time.monotonic()+30
                while time.monotonic() < deadline and proc.poll() is None:
                    if sock.exists():
                        result = sp.run([cli, "--socket="+str(sock), "status", "--json"], capture_output=True, timeout=5)
                        if result.stdout:
                            try: status = json.loads(result.stdout)
                            except json.JSONDecodeError: continue
                            if status.get("BackendState") in ("NeedsLogin", "Stopped"):
                                prefs = json.loads(sp.check_output([cli, "--socket="+str(sock), "debug", "prefs"], timeout=5))
                                assert "TailNovaBypassRoutes" in prefs and not prefs["TailNovaBypassRoutes"], "fresh core is missing bypass capability or ships default exclusions"
                                print(f"PASS bundled Linux {version}: fresh daemon, private socket, empty bypass rules, no login")
                                return
                    time.sleep(.15)
                raise AssertionError("bundled daemon did not reach its first-run state: " + (root / "log").read_text(errors="replace")[-1400:])
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try: proc.wait(timeout=10)
                    except sp.TimeoutExpired:
                        proc.kill()
                        proc.wait()


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("deb")
    p.add_argument("--vm-daemon", action="store_true", help="Opt in to executing the bundled daemon in a disposable offline Linux VM")
    args = p.parse_args()
    smoke(args.deb, args.vm_daemon)
