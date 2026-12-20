"""Linux integration test. Run under an ordinary UID with an isolated fixture."""
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time

root = Path(tempfile.mkdtemp(prefix="tb-guard-"))
source = Path("android/guard/guard.cpp").read_text()
# Use the invoking UID on both ends of the socket. All paths including the
# daemon executable point into a fresh private directory.
source = source.replace("/data/adb/tailscale", str(root))
source = source.replace("getuid()!=0", "getuid()!=geteuid()").replace("!cred.uid", "cred.uid==geteuid()")
assert "/data/adb" not in source
os.chdir(root)
Path("guard.cpp").write_text(source)
subprocess.run(["g++", "-std=c++20", "-Wall", "-Werror", "guard.cpp", "-o", "guard"], check=True)
for folder in ("run", "mod", "scripts", "bin", "drop"):
    Path(folder).mkdir()
os.environ.update(TS_MOD_DIR=str(root / "mod"), TS_DROP_DIR=str(root / "drop"),
                  TS_UPDATE_AUTO="false", TS_RECEIVE_INTERVAL="60")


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
executable("scripts/tailscaled.receive", 'echo "$1" >> run/deliveries\n')
executable("scripts/tailscaled.service", """
case "$1" in
  stop) echo stopped >run/daemon.wanted; exec ./guard stop "$(./guard child)" ;;
  start) echo running >run/daemon.wanted ;;
esac
[ "$(cat run/daemon.wanted)" = running ] && exec ./guard start 0
""")
wanted = Path("run/daemon.wanted")
wanted.write_text("stopped\n")
guard = subprocess.Popen(["./guard", "serve"], stdout=subprocess.DEVNULL)
try:
    wait(lambda: request("ping") == "")
    assert request("child") is None and request("start", "0") is None
    assert request("serve") == ""  # second instance loses the lock
    Path("files/user").mkdir(parents=True,exist_ok=True)
    Path("files/user/incoming").write_text("private")
    wanted.write_text("running\n")
    wait(lambda: request("child"))
    child = request("child")
    assert request("stop", str(int(child) + 1)) is None
    assert request("child") == child
    deliveries = Path("run/deliveries")
    wait(lambda: deliveries.exists() and "pull" in deliveries.read_text())
    assert deliveries.read_text().splitlines() == ["pull"]
    Path("files/user/incoming").rename("exported")
    Path("drop/test.partial").write_text("hello")
    Path("drop/test.partial").rename("drop/test")
    wait(lambda: "event" in deliveries.read_text())
    os.kill(int(child), signal.SIGTERM)
    wait(lambda: request("child") not in (None, child))
    child = request("child")
    Path("bin/tailscaled").rename("bin/previous")
    executable("bin/tailscaled", "exec sleep 121\n")
    wanted.write_text("stopped\n")
    assert request("stop", child) == child
    time.sleep(1.2)
    assert request("child") is None
    wanted.write_text("running\n")
    wait(lambda: request("child"))
    Path("mod/disable").touch()
    wait(lambda: request("child") is None)
    Path("mod/disable").rename("mod/enabled")
    wait(lambda: request("child"))
    print("guard ownership, delivery, crash recovery, stop and disable: PASS")
finally:
    wanted.write_text("stopped\n")
    child = request("child")
    if child:
        request("stop", child)
    guard.terminate()
    guard.wait(timeout=5)
