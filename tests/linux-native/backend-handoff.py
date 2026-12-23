#!/usr/bin/env python3
"""Test packaged handoff rules against a real user systemd; use only temporary dummy units."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import time

root = Path(__file__).resolve().parents[2] / "desktop/linux"
systemctl = ["/usr/bin/systemctl", "--user"]
runtime = Path(os.environ.get("XDG_RUNTIME_DIR", f"/run/user/{os.getuid()}"))
os.environ["XDG_RUNTIME_DIR"] = str(runtime)
if subprocess.run(systemctl + ["show-environment"], stdout=subprocess.DEVNULL,
                  stderr=subprocess.DEVNULL).returncode:
    print("SKIP backend handoff: no user systemd manager")
    raise SystemExit(77)

with tempfile.TemporaryDirectory(prefix="tailnova-handoff-") as tmp:
    tmp = Path(tmp)
    official, private = (f"{tmp.name}-{s}.service" for s in ("official", "private"))
    bus = dict(os.environ, DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/bus")
    helper = tmp / "backend"
    # Only substitute the unit name. The selector still queries a real manager
    # and parses its D-Bus replies. No system service or network state is touched.
    source = (root / "backend.cpp").read_text().replace('"tailscaled.service"', f'"{official}"')
    (tmp / "backend.cpp").write_text(source)
    flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "gio-2.0"], text=True))
    subprocess.run(["c++", "-std=c++20", "-DTAILNOVA_BACKEND_TOOL", "-I", str(root),
                    str(tmp / "backend.cpp"), *flags, "-o", str(helper)], check=True)

    # Exercise the public launcher too. Replace only the installed paths with
    # fixture paths; each mock client identifies itself, preserving arguments.
    launcher = (root / "tailnova").read_text()
    for src, name in [("/usr/bin/tailscale", "official-cli"), ("/usr/lib/tailnova/core/tailscale", "private-cli")]:
        client = tmp / name
        client.write_text('#!/bin/sh\nprintf "%s\\n" "' + name + '" "$@"\n')
        client.chmod(0o700)
        launcher = launcher.replace(src, str(client))
    wrapper = tmp / "tailnova"
    wrapper.write_text(launcher.replace("/usr/lib/tailnova/tailnova-backend", str(helper)))
    def cli(*args):
        return subprocess.run(["/bin/sh", str(wrapper), *args], env=bus, capture_output=True, text=True, timeout=5)

    def ctl(*args, **kw):
        return subprocess.run(systemctl + list(args), timeout=15, **kw)

    def selected():
        return subprocess.check_output([str(helper)], env=bus, text=True, timeout=5).strip()

    def wait_active(service, expect):
        for _ in range(100):
            if (ctl("is-active", "--quiet", service).returncode == 0) == expect:
                return
            time.sleep(0.05)
        raise AssertionError(f"{service}: expected active={expect}")

    units = runtime / "systemd/user"
    units.mkdir(parents=True, exist_ok=True)
    official_file, private_file = units / official, units / private
    assert not official_file.exists() and not private_file.exists()
    dropin = (root / "50-tailnova-official-first.conf").read_text().replace("tailnova-core.service", private)
    dropin = dropin.replace("+/usr/bin/systemctl stop", "/usr/bin/systemctl --user stop")
    private_unit = (root / "tailnova-core.service").read_text().splitlines()
    rules = "\n".join(s for s in private_unit if s.startswith(("ExecCondition=", "ExecStartPre=", "ExecStopPost=")))
    rules = (rules.replace("/usr/lib/tailnova/tailnova-backend", str(helper))
             .replace("/run/tailnova-core/", f"{runtime}/{tmp.name}/")
             .replace("/usr/lib/tailnova/core/tailscaled --cleanup --tun=tailnova0",
                      f"/usr/bin/touch {tmp}/cleaned"))
    try:
        assert selected() == "private"  # official unit absent
        assert cli("status").stdout.splitlines() == ["private-cli", "status"]
        private_file.write_text(f"[Unit]\nDescription=TailNova private test worker\n[Service]\n"
                                f"Environment=DBUS_SYSTEM_BUS_ADDRESS={bus['DBUS_SYSTEM_BUS_ADDRESS']}\n"
                                f"RuntimeDirectory={tmp.name}\n{rules}\nExecStart=/usr/bin/sleep infinity\n")
        ctl("daemon-reload", check=True)
        ctl("start", private, check=True)
        wait_active(private, True)
        official_file.write_text("[Service]\nExecStart=/usr/bin/sleep infinity\n" + dropin)
        ctl("daemon-reload", check=True)
        ctl("start", official, check=True)
        wait_active(private, False)
        assert selected() == "official"
        assert cli("status", "--json").stdout.splitlines() == ["official-cli", "status", "--json"]
        assert cli("file", "cp", "example with spaces", "device:").stdout.splitlines() == [
            "official-cli", "file", "cp", "example with spaces", "device:"]
        assert cli("logout").returncode != 0  # cannot mutate the official account through TailNova
        (tmp / "cleaned").unlink()  # the real previous private worker cleaned up
        ctl("start", private, check=True)  # install/restart must leave the official node alone
        wait_active(private, False)
        wait_active(official, True)
        assert not (tmp / "cleaned").exists()  # rejected start must not clean official routes
        ctl("stop", official, check=True)
        wait_active(private, True)
        assert selected() == "private"
        assert cli("status").stdout.splitlines() == ["private-cli", "status"]
        ctl("start", official, check=True)
        wait_active(private, False)
        print("PASS: absent -> private -> official -> private -> official; no duplicate workers")
    finally:
        # Remove the fallback rule first so clean-up cannot reactivate the fixture.
        if official_file.exists():
            official_file.write_text("[Service]\nExecStart=/usr/bin/sleep infinity\n")
        ctl("daemon-reload")
        ctl("stop", official, private, stderr=subprocess.DEVNULL)
        for path in (official_file, private_file):
            path.unlink(missing_ok=True)
        ctl("daemon-reload")
