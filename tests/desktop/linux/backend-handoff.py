#!/usr/bin/env python3
"""Real user-systemd rules, masks and backend selector; only dummy fixture units."""
import os
from pathlib import Path
import shlex
import stat
import sys
import subprocess
import tempfile
import time

root = Path(__file__).resolve().parents[3] / "desktop/linux"
systemctl = ["/usr/bin/systemctl", "--user"]
# Never accept an inherited bus address or runtime directory. This fixture uses
# only the logged-in user's own manager, not a remote or system manager.
uid = os.getuid()
runtime = Path(f"/run/user/{uid}")
user_socket = runtime / "bus"
def skip(reason):
    print(f"SKIP backend handoff: {reason}")
    raise SystemExit(77)
if uid == 0:
    skip("requires an ordinary user's systemd manager")
try:
    rstat, bstat = runtime.stat(), user_socket.stat()
    if runtime.is_symlink() or user_socket.is_symlink() or rstat.st_uid != uid or bstat.st_uid != uid or not stat.S_ISSOCK(bstat.st_mode):
        skip("canonical user runtime/bus is not owned by this user")
except OSError:
    skip("canonical user bus is unavailable")
bus = {key: value for key, value in os.environ.items()
       if not key.startswith(("DBUS_", "SYSTEMD_"))}
address = f"unix:path={user_socket}"
bus.update(XDG_RUNTIME_DIR=str(runtime), DBUS_SESSION_BUS_ADDRESS=address,
           DBUS_SYSTEM_BUS_ADDRESS=address, LC_ALL="C.UTF-8")
if subprocess.run(systemctl + ["show-environment"], env=bus, stdout=subprocess.DEVNULL,
                  stderr=subprocess.DEVNULL, timeout=10).returncode:
    skip("no user systemd manager")

with tempfile.TemporaryDirectory(prefix="tailnova-handoff-") as name:
    tmp = Path(name)
    official, private = (f"{tmp.name}-{s}.service" for s in ("official", "private"))
    helper = tmp / "backend"
    source = (root / "backend.cpp").read_text().replace('"tailscaled.service"', f'"{official}"').replace('"tailnova-core.service"', f'"{private}"')
    (tmp / "backend.cpp").write_text(source)
    # The optimized selector reads canonical systemd Unit object paths first.
    # Rewrite both names AND paths, otherwise a real-name Unit already loaded in
    # this user manager could be queried in place of an isolated fixture unit.
    def unit_path(unit):
        label = "".join(chr(byte) if (65 <= byte <= 90 or 97 <= byte <= 122 or
                                      (i and 48 <= byte <= 57)) else f"_{byte:02x}"
                        for i, byte in enumerate(unit.encode("utf-8")))
        return "/org/freedesktop/systemd1/unit/" + label
    header = (root / "backend.hpp").read_text()
    for actual, dummy in (("tailscaled.service", official), ("tailnova-core.service", private)):
        old, new = unit_path(actual), unit_path(dummy)
        assert old in header
        header = header.replace(old, new)
    (tmp / "backend.hpp").write_text(header)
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
        return subprocess.run(["/bin/sh", str(wrapper), *args], env=bus, capture_output=True, text=True, timeout=10)
    def ctl(*args, **kw):
        return subprocess.run(systemctl + list(args), env=bus, timeout=20, **kw)
    def selected():
        result=subprocess.run([str(helper)],env=bus,capture_output=True,text=True,timeout=10)
        return result.stdout.strip() if result.returncode==0 else "unavailable"
    def wait_active(service,expect):
        for _ in range(200):
            if (ctl("is-active","--quiet",service).returncode==0)==expect:return
            time.sleep(.05)
        raise AssertionError(f"{service}: expected active={expect}")
    units=runtime/"systemd/user";units.mkdir(parents=True,exist_ok=True)
    official_file,private_file=units/official,units/private
    for unit_file in (official_file, private_file):
        assert not os.path.lexists(unit_file), f"fixture unit collision: {unit_file}"
        for config in (Path.home()/".config/systemd/user", Path(bus.get("XDG_CONFIG_HOME",Path.home()/".config"))/"systemd/user"):
            assert not os.path.lexists(config/unit_file.name), "fixture mask collision"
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
    except BaseException:
        # Report only fixture state before cleanup; a real account/service is
        # never queried. Keep the first failure even if diagnostics are absent.
        try: ctl("--no-pager", "status", official, private, check=False)
        except (OSError, subprocess.TimeoutExpired): pass
        raise
    finally:
        cleanup_errors = []
        for action in ("stop", "unmask", "disable"):
            try: ctl(action, official, private, stderr=subprocess.DEVNULL)
            except (OSError, subprocess.TimeoutExpired) as exc: cleanup_errors.append(str(exc))
        for path in (official_file, private_file):
            try: path.unlink(missing_ok=True)
            except OSError as exc: cleanup_errors.append(str(exc))
        try: ctl("daemon-reload", check=True)
        except (OSError, subprocess.SubprocessError) as exc: cleanup_errors.append(str(exc))
        if cleanup_errors:
            print(f"Fixture cleanup incomplete for {official}, {private}: {cleanup_errors}", file=sys.stderr)
            if sys.exc_info()[0] is None: raise RuntimeError("dummy systemd unit cleanup failed")
