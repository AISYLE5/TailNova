#!/usr/bin/env python3
"""Opt-in smoke test inside an isolated Linux network *and mount* namespace.
Set TAILNOVA_TEST_REAL_MOUNT=1 and bind 100.100.100.100/32 to loopback in a new
network namespace with no other interfaces and a private mount namespace, then
run as an ordinary user: taildrive-mount.py RCLONE ORIGINAL_NET_INODE ORIGINAL_MNT_INODE.
No real daemon, accounts, fstab edits or tailnet are used. The caller must capture
both original namespace inode numbers before unsharing.
"""
from pathlib import Path
from unittest.mock import patch
import json, os, shutil, socket, subprocess, sys, tempfile, time
from fixture_support import load_taildrive, require_desktop_user, skip

if os.environ.get("TAILNOVA_TEST_REAL_MOUNT") != "1":
    skip("real WebDAV/FUSE mount is opt-in; set TAILNOVA_TEST_REAL_MOUNT=1")
require_desktop_user()
if len(sys.argv) != 4:
    raise SystemExit("usage: taildrive-mount.py RCLONE ORIGINAL_NET_INODE ORIGINAL_MNT_INODE")
for ns, original in zip(("net", "mnt"), sys.argv[2:4], strict=True):
    assert (Path("/proc/self/ns")/ns).stat().st_ino != int(original), "run in isolated "+ns+" namespace"
ip = shutil.which("ip")
if not ip or not os.access("/dev/fuse", os.R_OK | os.W_OK) or not Path("/usr/bin/fusermount3").is_file():
    skip("mount fixture requires iproute2, /dev/fuse and fusermount3")
links = json.loads(subprocess.check_output([ip, "-j", "address", "show"], text=True, timeout=5))
assert {link["ifname"] for link in links} == {"lo"}, "isolated network must contain only loopback"
assert any(a.get("local") == "100.100.100.100" and a.get("prefixlen") == 32
           for a in links[0].get("addr_info", [])), "fixture address not bound to loopback"
# A shared mount namespace could propagate changes outside this fixture.
for line in Path("/proc/self/mountinfo").read_text().splitlines():
    fields = line.split(" - ", 1)[0].split()
    if fields[4] == "/":
        assert not any(field.startswith("shared:") for field in fields[6:]), "mount root must be private"
        break
else:
    raise AssertionError("cannot verify private mount root")
d = load_taildrive()
prog=str(Path(sys.argv[1]).resolve(strict=True));d.RCLONE=prog
with tempfile.TemporaryDirectory(prefix="taildrive-e2e-") as tmp:
    base=Path(tmp);remote=base/"remote";target=base/"target";target.mkdir()
    sample=remote/"demo"/"pc"/"docs"/"合同 #1.txt";sample.parent.mkdir(parents=True);sample.write_text("fixture",encoding="utf-8")
    server=subprocess.Popen([prog,"serve","webdav",str(remote),"--addr","100.100.100.100:8080","--config","/dev/null"],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    try:
        for i in range(75):
            if server.poll() is not None:raise RuntimeError("test server stopped")
            try:
                with socket.create_connection(("100.100.100.100",8080),timeout=.2):break
            except OSError:time.sleep(.15)
        else:raise RuntimeError("fixture WebDAV server did not become ready")
        with patch.object(d,"dialog",return_value=str(target)),patch.object(d,"backend",return_value="private"),patch.object(d,"identity",return_value="fixture"),patch.object(d,"confirm",return_value=True),patch.object(d,"info"):
            d.mount("private","fixture")
        assert str(target) in d.mounts(), "unrecognized mount"
        mounted=target/"demo"/"pc"/"docs";assert (mounted/sample.name).read_text()=="fixture"
        copy=mounted/"new file.txt";copy.write_text("uploaded")
        for _ in range(50):
            if (sample.parent/copy.name).exists():break
            time.sleep(.1)
        assert (sample.parent/copy.name).read_text()=="uploaded"
        with patch.object(d,"menu",side_effect=["unmount",str(target),None]),patch.object(d,"confirm",return_value=True),patch.object(d,"info",side_effect=RuntimeError):
            d.main()
        assert not target.is_mount() and not list(target.iterdir())
        assert sample.read_text()=="fixture"
        print("PASS real Taildrive WebDAV FUSE mount / list / read / write / safe unmount")
    finally:
        if target.is_mount():subprocess.run(["/usr/bin/fusermount3","-u","--",str(target)],check=False)
        server.terminate();server.wait(8)
