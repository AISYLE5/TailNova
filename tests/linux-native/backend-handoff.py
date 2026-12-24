#!/usr/bin/env python3
"""Real user-systemd rules, masks and backend selector; only dummy fixture units."""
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

with tempfile.TemporaryDirectory(prefix="tailnova-handoff-") as name:
    tmp = Path(name)
    official, private = (f"{tmp.name}-{s}.service" for s in ("official", "private"))
    bus = dict(os.environ, DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/bus")
    helper = tmp / "backend"
    source = (root / "backend.cpp").read_text().replace('"tailscaled.service"', f'"{official}"').replace('"tailnova-core.service"', f'"{private}"')
    (tmp / "backend.cpp").write_text(source)
    flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "gio-2.0"], text=True))
    subprocess.run(["c++", "-std=c++20", "-DTAILNOVA_BACKEND_TOOL", "-I", str(root),
                    str(tmp / "backend.cpp"), *flags, "-o", str(helper)], check=True)
    launcher = (root / "tailnova").read_text()
    for src, label in [("/usr/bin/tailscale", "official-cli"), ("/usr/lib/tailnova/core/tailscale", "private-cli")]:
        client = tmp / label
        client.write_text('#!/bin/sh\nprintf "%s\\n" "' + label + '" "$@"\n')
        client.chmod(0o700)
        launcher = launcher.replace(src, str(client))
    wrapper = tmp / "tailnova"
    wrapper.write_text(launcher.replace("/usr/lib/tailnova/tailnova-backend", str(helper)))
    def cli(*args):
        return subprocess.run(["/bin/sh", str(wrapper), *args], env=bus, capture_output=True, text=True, timeout=5)
    def ctl(*args, **kw):
        return subprocess.run(systemctl + list(args), timeout=15, **kw)
    def selected():
        result=subprocess.run([str(helper)],env=bus,capture_output=True,text=True,timeout=5)
        return result.stdout.strip() if result.returncode==0 else "unavailable"
    def wait_active(service,expect):
        for _ in range(100):
            if (ctl("is-active","--quiet",service).returncode==0)==expect:return
            time.sleep(.05)
        raise AssertionError(f"{service}: expected active={expect}")
    units=runtime/"systemd/user";units.mkdir(parents=True,exist_ok=True)
    official_file,private_file=units/official,units/private
    assert not official_file.exists() and not private_file.exists()
    private_unit=(root/"tailnova-core.service").read_text().splitlines()
    rules="\n".join(s for s in private_unit if s.startswith(("ExecCondition=","ExecStartPre=","ExecStopPost=")))
    rules=rules.replace("/usr/lib/tailnova/tailnova-backend",str(helper)).replace("/run/tailnova-core/",f"{runtime}/{tmp.name}/").replace("/usr/lib/tailnova/core/tailscaled --cleanup --tun=tailnova0",f"/usr/bin/touch {tmp}/cleaned")
    conflict=next(s for s in private_unit if s.startswith("Conflicts=")).replace("tailscaled.service",official)
    order=next(s for s in private_unit if s.startswith("After=")).replace("network-pre.target ","").replace("tailscaled.service",official)
    try:
        private_file.write_text(f"[Unit]\nDescription=TailNova private test worker\n{conflict}\n{order}\n[Service]\nEnvironment=DBUS_SYSTEM_BUS_ADDRESS={bus['DBUS_SYSTEM_BUS_ADDRESS']}\nRuntimeDirectory={tmp.name}\n{rules}\nExecStart=/usr/bin/sleep infinity\n[Install]\nWantedBy=default.target\n")
        ctl("daemon-reload",check=True)
        assert selected()=="unavailable" # stopped, not a usable profile
        ctl("start",private,check=True);wait_active(private,True)
        assert selected()=="private" and cli("status").stdout.splitlines()==["private-cli","status"]
        official_file.write_text("[Service]\nExecStart=/usr/bin/sleep infinity\n[Install]\nWantedBy=default.target\n")
        ctl("daemon-reload",check=True)
        # Native persistent mask blocks the old unit before its graceful stop.
        ctl("--no-reload","mask",private,check=True);ctl("stop",private,check=True);ctl("daemon-reload",check=True);wait_active(private,False)
        assert (tmp/"cleaned").exists()
        ctl("start",official,check=True);wait_active(official,True)
        assert selected()=="official"
        assert cli("status","--json").stdout.splitlines()==["official-cli","status","--json"]
        assert cli("file","cp","example with spaces","device:").stdout.splitlines()==["official-cli","file","cp","example with spaces","device:"]
        assert cli("logout").returncode!=0
        (tmp/"cleaned").unlink()
        assert ctl("start",private,stderr=subprocess.DEVNULL).returncode!=0
        wait_active(official,True);assert not (tmp/"cleaned").exists()
        ctl("stop",official,check=True);time.sleep(.5)
        wait_active(private,False);assert selected()=="unavailable"
        ctl("mask",official,check=True);ctl("unmask",private,check=True)
        ctl("start",private,check=True);wait_active(private,True)
        assert selected()=="private"
        assert ctl("start",official,stderr=subprocess.DEVNULL).returncode!=0
        ctl("stop",private,check=True);time.sleep(.5)
        wait_active(official,False);assert selected()=="unavailable"
        ctl("start",private,check=True)
        # Even an administrator explicitly overriding the mask cannot start
        # official before the private unit's ordered stop and cleanup.
        ctl("unmask",official,check=True)
        (tmp/"cleaned").unlink(missing_ok=True)
        official_file.write_text(f"[Service]\nExecStartPre=/usr/bin/test -f {tmp}/cleaned\nExecStart=/usr/bin/sleep infinity\n[Install]\nWantedBy=default.target\n")
        ctl("daemon-reload",check=True);ctl("start",official,check=True)
        wait_active(private,False);wait_active(official,True)
        assert (tmp/"cleaned").exists() and selected()=="unavailable" # both unmasked
        ctl("mask",private,check=True);assert selected()=="official"
        print("PASS persistent mask, manual stop without fallback, ordered conflicting service cleanup, and paired backend selector")
    finally:
        ctl("stop",official,private,stderr=subprocess.DEVNULL)
        ctl("unmask",official,private,stderr=subprocess.DEVNULL)
        ctl("disable",official,private,stderr=subprocess.DEVNULL)
        for path in (official_file,private_file):path.unlink(missing_ok=True)
        ctl("daemon-reload")
