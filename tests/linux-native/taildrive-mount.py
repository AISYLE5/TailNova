#!/usr/bin/env python3
"""Opt-in smoke test inside an isolated Linux network *and mount* namespace.
Bind 100.100.100.100/32 to loopback in that namespace, then run as an ordinary
user. No real daemon, accounts, fstab edits or tailnet are used.
"""
from pathlib import Path
from unittest.mock import patch
import importlib.util, os, socket, subprocess, sys, tempfile, time
spec=importlib.util.spec_from_file_location("td",Path(__file__).resolve().parents[2]/"desktop/linux/taildrive.py")
d=importlib.util.module_from_spec(spec);spec.loader.exec_module(d)
assert os.getuid()!=0
for ns, original in zip(("net","mnt"),sys.argv[2:4],strict=True):
    assert (Path("/proc/self/ns")/ns).stat().st_ino != int(original), "run in isolated "+ns+" namespace"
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
