#!/usr/bin/env python3
"""Isolated policy/UI workflow fixtures; never contact system services or mount drives."""
import importlib.util
from pathlib import Path
from unittest.mock import patch
import tempfile
spec=importlib.util.spec_from_file_location("td",Path(__file__).resolve().parents[2]/"desktop/linux/taildrive.py")
d=importlib.util.module_from_spec(spec);spec.loader.exec_module(d)
base=d.BASE
assert d.good_name("share (2026)") and not d.good_name("../private")
assert d.shares("name      path        as\n------    --------    ----\na b 24    /tmp/a b    user")=={"a b 24":("/tmp/a b","user")}
raw=f"10 4 0:22 / /home/me/My\\040Drive rw - fuse.rclone {d.DEV} rw\n11 4 0:24 / /unrelated rw - fuse.rclone other rw\n12 4 0:25 / /dav rw - fuse {base}/ rw\n13 4 0:26 / /foreign rw - fuse http://example.org rw\n"
assert d.ownmounts(raw)=={"/home/me/My Drive":("fuse.rclone","10","0:22"),"/dav":("fuse","12","0:25")}
assert d.permitted_fstab(f"{base} /home/me/My\\040Drive davfs user,noauto 0 0","/home/me/My Drive")
assert not d.permitted_fstab(f"{base} /mnt/x davfs defaults 0 0","/mnt/x")
assert not d.permitted_fstab("http://other /mnt/x davfs user 0 0","/mnt/x")
with patch.object(d,"backend",return_value="official"),patch.object(d,"identity",return_value="other"),patch.object(d,"shell") as called:
    try:d.drive("official","unshare","docs",scope="original")
    except ValueError:pass
    else:raise AssertionError("stale account")
    called.assert_not_called()
with tempfile.TemporaryDirectory() as tmp,patch.object(d.os,"getuid",return_value=1000),patch.object(d,"backend",return_value="private"),patch.object(d,"identity",return_value="node"),patch.object(d,"capabilities",return_value={"drive:share"}),patch.object(d,"local_snapshot",return_value=("private","node",{},"",{"drive:share"})),patch.object(d,"ask",side_effect=["add",None]),patch.object(d,"dialog",return_value=tmp),patch.object(d,"share_name",return_value="docs"),patch.object(d,"confirm",return_value=True),patch.object(d,"drive",side_effect=["name    path    as\n----    ----    --","ok"]) as calls:
    d.main()
    assert calls.call_args_list[-1].args==("private","share","docs",str(Path(tmp).resolve()))
with patch.object(d.os,"getuid",return_value=1000),patch.object(d,"local_snapshot",return_value=(None,None,{},"",None)),patch.object(d,"ask",side_effect=["advanced",None]),patch.object(d,"menu",side_effect=["unmount","/mnt/test"]),patch.object(d,"mounts",side_effect=[{"/mnt/test":("fuse.rclone","1","0:22")},{"/mnt/test":("fuse.rclone","2","0:23")}]),patch.object(d,"confirm",return_value=True),patch.object(d,"info"),patch.object(d,"shell") as called:
    d.main();called.assert_not_called()
print("PASS Linux Taildrive share, scoped actions and mount ownership")

from io import StringIO
class LocalList:
    def __init__(self,frames):
        self.stdin=StringIO();self.stdout=StringIO(frames)
    def __enter__(self):return self
    def __exit__(self,*args):pass
    def poll(self):return 0

for frames, selections, opened in [
    ("list 1\nNetwork\nnet\nlist 1\nComputer\npc\nlist 1\nFolder\nmovie films\nopen 0\n/net/pc/movie films\n",["0","0","0"],True),
    ("empty 0\nNo visible shares\n",[],False),("error 0\nAccess denied\n",[],False)]:
    h=LocalList(frames)
    with patch.object(d.subprocess,"Popen",return_value=h),patch.object(d,"identity",return_value="1:n1"),patch.object(d,"menu",side_effect=selections),patch.object(d,"info"),patch.object(d,"shell") as call:
        d.browse("private","1:n1")
        if opened:call.assert_called_once_with(["/usr/bin/gio","open","dav://100.100.100.100:8080/net/pc/movie%20films/"])
        else:call.assert_not_called()
for caps,blocked in [(None,True),(set(),True),({"drive:access"},False)]:
    with patch.object(d.os,"getuid",return_value=1000),patch.object(d,"local_snapshot",return_value=("official","1:n1",{},"",caps)),patch.object(d,"ask",side_effect=["browse",None]) as choose,patch.object(d,"backend",return_value="official"),patch.object(d,"identity",return_value="1:n1"),patch.object(d,"capabilities",return_value=caps),patch.object(d,"shell") as external,patch.object(d,"browse") as browse:
        d.main()
        assert browse.called!=blocked
        assert choose.call_args.args[1]==""
        if blocked:assert choose.call_args.args==("unavailable" if caps is None else "setup","",[])
        external.assert_not_called()
with patch.object(d.os,"getuid",return_value=1000),patch.object(d,"local_snapshot",return_value=(None,None,{},"",None)),patch.object(d,"ask",side_effect=["console",None]),patch.object(d,"backend") as service,patch.object(d,"shell") as external:
    d.main();external.assert_called_once_with(["/usr/bin/gio","open","https://console.tailscale.com/admin/acls/file"]);service.assert_not_called()
print("PASS Linux browse, scoped actions, inline setup and explicit console navigation")

# A visible, selected row cannot be used to alter a share that has changed.
for changed_scope,changed_path in [(True,False),(False,True),(False,False)]:
    expected="1:n1"
    current="2:n2" if changed_scope else expected
    shown={"sample":("/old","user")}
    table="name      path    as\n------    ----    --\nsample    "+("/new" if changed_path else "/old")+"    user"
    with patch.object(d.os,"getuid",return_value=1000),patch.object(d,"local_snapshot",return_value=("private",expected,shown,"",{"drive:share"})),patch.object(d,"ask",side_effect=["stop:0",None]),patch.object(d,"backend",return_value="private"),patch.object(d,"identity",return_value=current),patch.object(d,"capabilities",return_value={"drive:share"}),patch.object(d,"confirm",return_value=True),patch.object(d,"info"),patch.object(d,"drive",side_effect=[table,"done"]) as calls:
        d.main()
        assert any(c.args[1]=="unshare" for c in calls.call_args_list)==(not changed_scope and not changed_path)
print("PASS share selection and changed folder/account")

# The policy, not whether a directory has been published, selects the workspace.
for caps,mode in ((set(),"setup"),(None,"unavailable"),({"drive:access"},"workspace-remote"),
                  ({"drive:share"},"workspace-local"),({"drive:access","drive:share"},"workspace")):
    with patch.object(d.os,"getuid",return_value=1000),patch.object(d,"local_snapshot",return_value=("private","fixture",{},"",caps)),patch.object(d,"ask",return_value=None) as ask:
        d.main();assert ask.call_args.args[0]==mode
with patch.object(d.os,"getuid",return_value=1000),patch.object(d,"local_snapshot",side_effect=ValueError("Temporary read failure")),patch.object(d,"ask",return_value=None) as ask:
    d.main();ask.assert_called_once_with("unavailable","",[])
print("PASS Taildrive capabilities and transient read errors do not select setup")
