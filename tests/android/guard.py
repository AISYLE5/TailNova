"""Linux integration test for android/guard/guard.cpp.

Runs the guard as an ordinary user against private fixtures, including
ownership checks, delivery hints, crash recovery, stop and module disable.
"""
import os
from pathlib import Path
import signal
import socket
import struct
import subprocess
import tempfile
import time

REPO_ROOT = Path(__file__).resolve().parents[2]


def require(ok, message):
    if not ok:
        raise AssertionError(message)


def main():
    old_cwd = os.getcwd()
    with tempfile.TemporaryDirectory(prefix="tn-guard-") as temp:
        try:
            run(Path(temp))
        finally:
            os.chdir(old_cwd)


def run(root):
    source = (REPO_ROOT / "android/guard/guard.cpp").read_text(encoding="utf-8")
    # Use the invoking UID on both ends of the socket. All paths including the
    # daemon executable point into a fresh private directory.
    source = source.replace("/data/adb/tailscale", str(root))
    source = source.replace("getuid()!=0", "getuid()!=geteuid()").replace("!cred.uid", "cred.uid==geteuid()")
    source = source.replace("/data/adb/modules/tailnova", str(root / "mod"))
    source = source.replace("/data/adb/modules_update/tailnova", str(root / "staged"))
    require("/data/adb" not in source, "guard source still references device paths")
    require("getuid()!=geteuid()" in source and "cred.uid==geteuid()" in source,
            "guard ownership checks were not rewritten")
    # Exercise the existing maintenance backstop without a 90-second wait.
    require(source.count("constexpr int maintenanceInterval=90;") == 1, "maintenance cadence changed")
    source = source.replace("constexpr int maintenanceInterval=90;", "constexpr int maintenanceInterval=2;")

    os.chdir(root)
    Path("guard.cpp").write_text(source)
    subprocess.run(
        ["g++", "-std=c++20", "-Wall", "-Werror", "guard.cpp", "-o", "guard"],
        check=True,
    )
    for folder in ("run", "mod", "scripts", "bin", "drop"):
        Path(folder).mkdir()

    env = os.environ.copy()
    env.update(
        TS_MOD_DIR=str(root / "mod"),
        TS_DROP_DIR=str(root / "drop"),
        TS_UPDATE_AUTO="false",
    )

    def executable(path, script):
        Path(path).write_text("#!/bin/sh\nset -eu\n" + script)
        Path(path).chmod(0o700)

    def request(*args):
        result = subprocess.run(["./guard", *args], capture_output=True, text=True, timeout=9, env=env)
        return result.stdout.strip() if result.returncode == 0 else None

    def require_request(*args):
        value = request(*args)
        require(value is not None, f"guard {' '.join(args)} failed")
        return value

    def wait(condition, label, timeout=7.5):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if condition():
                return
            time.sleep(0.05)
        raise AssertionError("timed out waiting for " + label)

    executable("bin/tailscaled", "exec sleep 120\n")
    Path("bin/tn-guard").symlink_to("../guard")

    props = Path("mod/module.prop")
    props.write_text("id=tailnova\nname=TailNova\nversion=test\nversionCode=1\nauthor=test\ndescription=prose\n")
    wanted = Path("run/daemon.wanted")
    wanted.write_text("stopped\n")

    def description():
        lines = props.read_text().splitlines()
        return next((line.split("=", 1)[1] for line in lines if line.startswith("description=")), None)

    def wait_description(expected):
        wait(lambda: description() == expected, "description: " + expected)

    # The on-demand supervisor is detached rather than exec'd. Check that
    # its temporary pipe and duplicated stdio handles are not retained.
    require_request("service", "stop")
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as peer:
            peer.connect("run/guard.sock")
            pid, uid, _ = struct.unpack("3i", peer.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
            require(uid == os.getuid(), "unexpected supervisor owner")
        for entry in Path(f"/proc/{pid}/fd").iterdir():
            if int(entry.name) > 2:
                try:
                    target = os.readlink(entry)
                except FileNotFoundError:
                    continue  # an accepted socket may already have closed
                require(not target.startswith("pipe:") and target != "/dev/null" and not target.endswith("/run/runs.log"),
                        "detached supervisor retained unused descriptor")
    finally:
        require_request("service", "shutdown")

    server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    server.bind("run/core.sock")
    server.listen()
    server.settimeout(6)

    def accept_command(expected):
        # Rule synchronization can happen alongside unrelated file/admin IPC.
        # Any obsolete probe or unexpected protocol is a test failure.
        while True:
            connection, _ = server.accept()
            connection.settimeout(5)
            reader = connection.makefile("rb")
            line = reader.readline()
            if line == b"TN1 policy-sync\n" and line != expected:
                reader.close()
                connection.close()
                continue
            if line != expected:
                reader.close()
                connection.close()
                raise AssertionError(f"expected {expected!r}, got {line!r}")
            return connection, reader

    guard = subprocess.Popen(["./guard", "serve"], stdout=subprocess.DEVNULL, env=env)
    try:
        wait(lambda: request("ping") == "", "ping")
        wait_description("tailscaled stopped")
        require("version=test" in props.read_text(), "module.prop fields were not preserved")

        # While stopped or explicitly requested, start requests are rejected.
        require(request("child") is None and request("start", "0") is None, "stopped daemon accepted start")
        require(request("serve") == "", "second supervisor acquired the lock")
        require(request("health") is None, "obsolete network health command accepted")
        require(request("service", "repair") is None, "obsolete network repair command accepted")

        # Turning the wanted flag on starts the daemon.
        Path("files/user").mkdir(parents=True, exist_ok=True)
        Path("files/user/incoming").write_text("private")
        wanted.write_text("running\n")
        wait(lambda: request("child") not in (None, ""), "daemon start")
        wait_description("tailscaled running")
        child = require_request("child")

        require(request("stop", str(int(child) + 1)) is None, "wrong PID stopped the daemon")
        require(request("child") == child, "daemon changed after a rejected stop")

        # A completed private delivery gets a pull hint.
        connection, reader = accept_command(b"TN1 pull\n")
        with connection, reader:
            require(reader.read() == b"", "delivery hint unexpectedly awaited a reply")
        Path("files/user/incoming").rename("exported")

        # The admin session forwards requests to the daemon and relays replies.
        with subprocess.Popen(
            ["./guard", "session"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env
        ) as session:
            for body in (b"status\0", b"receive-dir\0/storage/a b\0"):
                session.stdin.write(struct.pack(">I", len(body)) + body)
                session.stdin.flush()
                connection, reader = accept_command(b"TN1 admin\n")
                with connection, reader:
                    require(reader.read() == b"running\0\0" + body,
                            "admin request was not framed")
                    connection.sendall(b'{"ok":true}\n')
                require(session.stdout.readline() == b'{"ok":true}\n', "admin reply was not relayed")
            session.stdin.close()
            require(session.wait(timeout=2) == 0, "session did not exit cleanly")

        # The upload pipe must relay progress before the body is complete,
        # and cancellation must use an independent core socket.
        transfer_id = b"0" * 32
        with subprocess.Popen(["./guard", "file"], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, env=env) as upload:
            header = transfer_id + b" peer 4 test.txt\n"
            upload.stdin.write(header)
            upload.stdin.flush()
            connection, reader = accept_command(b"TN1 file\n")
            with connection, reader:
                require(reader.readline() == header, "file header not relayed")
                connection.sendall(b"ready\n")
                require(upload.stdout.readline() == b"ready\n", "file ready not relayed")
                upload.stdin.write(b"ab")
                upload.stdin.flush()
                require(reader.read(2) == b"ab", "file body not relayed")
                connection.sendall(b"progress 2\n")
                require(upload.stdout.readline() == b"progress 2\n", "progress not relayed during upload")
                with subprocess.Popen(["./guard", "cancel"], stdin=subprocess.PIPE,
                                      stdout=subprocess.PIPE, env=env) as cancel:
                    cancel.stdin.write(b"file " + transfer_id + b"\n")
                    cancel.stdin.close()
                    control, control_reader = accept_command(b"TN1 cancel\n")
                    with control, control_reader:
                        require(control_reader.read() == b"file " + transfer_id + b"\n", "cancel frame not relayed")
                        control.sendall(b"cancelling\n")
                    require(cancel.stdout.readline() == b"cancelling\n" and cancel.wait(timeout=2) == 0,
                            "independent cancel reply not relayed")
                connection.sendall(b"cancelled\n")
            require(upload.stdout.readline() == b"cancelled\n" and upload.wait(timeout=2) == 0,
                    "file cancellation end not relayed")

        # Exported private files and new public arrivals trigger hints.
        Path("drop/test.partial").write_text("hello")
        Path("drop/test.partial").rename("drop/test")
        connection, reader = accept_command(b"TN1 arrival\n")
        with connection, reader:
            require(reader.read() == b"", "arrival hint unexpectedly awaited a reply")
        Path("drop/test").rename("exported-direct")

        # A missed private-file notification is recovered by the directory
        # backstop; rule maintenance sends a one-way command independently.
        Path("files/user/missed").write_text("missed IPC")
        connection, reader = accept_command(b"TN1 policy-sync\n")
        with connection, reader:
            require(reader.read() == b"", "rule reconciliation unexpectedly awaited a reply")
        connection, reader = accept_command(b"TN1 pull\n")
        with connection, reader:
            require(reader.read() == b"", "directory sweep unexpectedly awaited a reply")
        Path("files/user/missed").rename("exported-missed")
        require(request("child") == child, "functional maintenance restarted the daemon")

        # A killed daemon is restarted without touching module.prop.new.
        os.kill(int(child), signal.SIGTERM)
        wait(lambda: request("child") not in (None, "", child), "daemon restart")
        wait_description("tailscaled running")
        child = require_request("child")

        # Replacing the daemon binary and stopping it keeps the wanted flag
        # honored only for a matching stop request.
        Path("bin/tailscaled").rename("bin/previous")
        executable("bin/tailscaled", "exec sleep 121\n")
        wanted.write_text("stopped\n")
        require(request("stop", child) == child, "matching stop was rejected")
        wait(lambda: request("child") is None, "daemon stop")
        wait_description("tailscaled stopped")

        # Re-enabling the wanted flag starts the new daemon.
        wanted.write_text("running\n")
        wait(lambda: request("child") not in (None, ""), "restart after stop")
        wait_description("tailscaled running")

        # A module disable file stops it; removing it restarts it.
        Path("mod/disable").touch()
        wait(lambda: request("child") is None, "module disable")
        wait_description("tailscaled stopped")
        Path("mod/disable").rename("mod/enabled")
        wait(lambda: request("child") not in (None, ""), "module re-enable")
        wait_description("tailscaled running")
        require(not Path("mod/module.prop.new").exists(), "stale module.prop.new left behind")

        # Upgrade replacement must wait for the new process to publish its
        # control socket. The existing, stale pathname is not confirmation;
        # no network protocol response is needed for successful startup.
        child = require_request("child")
        refreshing = subprocess.Popen(["./guard", "service", "refresh"], env=env)
        try:
            wait(lambda: request("child") not in (None, "", child), "replacement process")
            require(refreshing.poll() is None, "refresh accepted a stale control socket")
            replacement = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            try:
                replacement.bind("run/core-fixture.sock")
                replacement.listen()
                replacement.settimeout(6)
                Path("run/core-fixture.sock").replace("run/core.sock")
            except Exception:
                replacement.close()
                raise
            server.close()
            server = replacement
            require(refreshing.wait(timeout=5) == 0, "published replacement did not complete refresh")
            require(request("child") not in (None, "", child), "replacement process disappeared")
        finally:
            if refreshing.poll() is None:
                refreshing.terminate()
                refreshing.wait(timeout=5)

        print("PASS guard")
    finally:
        try:
            try:
                wanted.write_text("stopped\n")
                child = request("child")
                if child:
                    request("stop", child)
            except Exception:
                pass  # Cleanup must not hide the original failure.
        finally:
            guard.terminate()
            try:
                guard.wait(timeout=5)
            except subprocess.TimeoutExpired:
                guard.kill()
                guard.wait(timeout=5)
            server.close()


if __name__ == "__main__":
    main()
