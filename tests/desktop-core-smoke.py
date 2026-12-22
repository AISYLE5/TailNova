"""Linux package smoke test: isolated daemon, no login, VPN adapter or service installation."""
import argparse
import json
from pathlib import Path
import subprocess as sp
import tempfile
import time


def smoke(deb):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        sp.run(["dpkg-deb", "-x", deb, root], check=True)
        core = root / "usr/lib/tailnova/core"
        version = json.loads((core / "seed.json").read_text())["lock"]["version"]
        control = sp.check_output(["dpkg-deb", "-f", deb, "Version"]).decode().strip()
        deps = sp.check_output(["dpkg-deb", "-f", deb, "Depends"], text=True)
        assert all(any(field.strip().startswith(name + " (") for field in deps.split(",")) for name in ("libc6","libgtk-4-1")), deps
        assert control.endswith("+ts" + version), control
        assert {p.name for p in (root / "usr/bin").iterdir()} == {"tailnova"}
        assert (root / "usr/lib/systemd/system/tailnova-core.service").is_file()
        assert (root / "usr/bin/tailnova").is_file()
        assert "Exec=tailnova gui" in (root/"usr/share/applications/org.aisyle.TailNova.desktop").read_text()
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
                            status = json.loads(result.stdout)
                            if status.get("BackendState") in ("NeedsLogin", "Stopped"):
                                print(f"PASS bundled Linux {version}: fresh daemon, private socket, no login")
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
    smoke(p.parse_args().deb)
