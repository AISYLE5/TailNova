"""Linux integration test. Run under an ordinary UID with an isolated fixture."""
import os
from pathlib import Path
import signal
import socket
import struct
import subprocess
import tempfile
import time

root = Path(tempfile.mkdtemp(prefix="tb-guard-"))
source = Path("android/guard/guard.cpp").read_text()
# Use the invoking UID on both ends of the socket. All paths including the
# daemon executable point into a fresh private directory.
source = source.replace("/data/adb/tailscale", str(root))
source = source.replace("getuid()!=0", "getuid()!=geteuid()").replace("!cred.uid", "cred.uid==geteuid()")
source = source.replace("/data/adb/modules/tailnova", str(root / "mod"))
source = source.replace("/data/adb/modules_update/tailnova", str(root / "staged"))
assert "/data/adb" not in source
os.chdir(root)
Path("guard.cpp").write_text(source)
subprocess.run(["g++", "-std=c++20", "-Wall", "-Werror", "guard.cpp", "-o", "guard"], check=True)
for folder in ("run", "mod", "scripts", "bin", "drop"):
    Path(folder).mkdir()
os.environ.update(TS_MOD_DIR=str(root / "mod"), TS_DROP_DIR=str(root / "drop"),
                  TS_UPDATE_AUTO="false")


def executable(path, script):
    Path(path).write_text("#!/bin/sh\nset -eu\n" + script)
    Path(path).chmod(0o700)


def request(*args):
    result = subprocess.run(["./guard", *args], capture_output=True, text=True, timeout=9)
    return result.stdout.strip() if not result.returncode else None


def wait(condition):
    for _ in range(150):
        if condition():
            return
        time.sleep(0.05)
    raise AssertionError("timeout waiting for " + str(condition))


executable("bin/tailscaled", "exec sleep 120\n")
Path("bin/tb-guard").symlink_to("../guard")
props = Path("mod/module.prop")
props.write_text("id=tailnova\nname=TailNova\nversion=test\nversionCode=1\nauthor=test\ndescription=prose\n")
wanted = Path("run/daemon.wanted")
wanted.write_text("stopped\n")


def description():
    lines = props.read_text().splitlines()
    return next((line.split("=", 1)[1] for line in lines if line.startswith("description=")), None)


def wait_description(expected):
    wait(lambda: description() == expected)


server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
server.bind("run/core.sock")
server.listen()
server.settimeout(6)
guard = subprocess.Popen(["./guard", "serve"], stdout=subprocess.DEVNULL)
try:
    wait(lambda: request("ping") == "")
    wait_description("tailscaled stopped")
    assert "version=test" in props.read_text()
    assert request("child") is None and request("start", "0") is None
    assert request("serve") == ""  # second instance loses the lock
    Path("files/user").mkdir(parents=True,exist_ok=True)
    Path("files/user/incoming").write_text("private")
    wanted.write_text("running\n")
    wait(lambda: request("child"))
    wait_description("tailscaled running")
    child = request("child")
    assert request("stop", str(int(child) + 1)) is None
    assert request("child") == child
    with server.accept()[0] as c:
        assert c.makefile("rb").readline() == b"TN4 pull\n"
    with subprocess.Popen(["./guard", "session"], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as session:
        for body in (b"status\0", b"receive-dir\0/storage/a b\0"):
            session.stdin.write(struct.pack(">I", len(body)) + body)
            session.stdin.flush()
            with server.accept()[0] as c:
                assert c.makefile("rb").read() == b"TN4 admin\nrunning\0\0" + body
                c.sendall(b'{"ok":true}\n')
            assert session.stdout.readline() == b'{"ok":true}\n'
        session.stdin.close()
        assert session.wait(timeout=2) == 0
    Path("files/user/incoming").rename("exported")
    Path("drop/test.partial").write_text("hello")
    Path("drop/test.partial").rename("drop/test")
    with server.accept()[0] as c:
        assert c.makefile("rb").readline() == b"TN4 arrival\n"
    os.kill(int(child), signal.SIGTERM)
    wait(lambda: request("child") not in (None, child))
    wait_description("tailscaled running")
    child = request("child")
    Path("bin/tailscaled").rename("bin/previous")
    executable("bin/tailscaled", "exec sleep 121\n")
    wanted.write_text("stopped\n")
    assert request("stop", child) == child
    time.sleep(1.2)
    assert request("child") is None
    wait_description("tailscaled stopped")
    wanted.write_text("running\n")
    wait(lambda: request("child"))
    wait_description("tailscaled running")
    Path("mod/disable").touch()
    wait(lambda: request("child") is None)
    wait_description("tailscaled stopped")
    Path("mod/disable").rename("mod/enabled")
    wait(lambda: request("child"))
    wait_description("tailscaled running")
    assert not Path("mod/module.prop.new").exists()
    print("guard ownership, delivery, crash recovery, stop and disable: PASS")
finally:
    wanted.write_text("stopped\n")
    child = request("child")
    if child:
        request("stop", child)
    guard.terminate()
    guard.wait(timeout=5)
