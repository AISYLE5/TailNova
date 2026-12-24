#!/usr/bin/env python3
"""Isolated policy/UI workflow fixtures; never contact system services or mount drives."""
from pathlib import Path
from unittest.mock import patch
import tempfile
import json
from io import StringIO
from fixture_support import load_taildrive, offline

d = load_taildrive()
# Fixtures must opt in to individual real localhost/socket operations below.
# A missing patch must fail, never connect to the production socket or CLI.
real_local_request = d.local_request
d.shell = d.local_request = offline
base=d.BASE
assert d.good_name("share (2026)") and not d.good_name("../private")
assert d.shares(b'[{"name":"a b 24","path":"/tmp/\\u8def\\u5f84","who":"user"}]')=={"a b 24":("/tmp/路径","user")}
assert d.shares(b"null")=={} and d.shares(b"[]")=={}
for invalid in [b'{}',b'[{"name":"a","path":"/","who":null}]',b'[{"name":"a","path":"/"},{"name":"a","path":"/"}]',b'[{"name":"a","path":"\\u0000"}]']:
    try:d.shares(invalid)
    except ValueError:pass
    else:raise AssertionError("invalid share response accepted")
raw=f"10 4 0:22 / /home/me/My\\040Drive rw - fuse.rclone {d.DEV} rw\n11 4 0:24 / /unrelated rw - fuse.rclone other rw\n12 4 0:25 / /dav rw - fuse {base}/ rw\n13 4 0:26 / /foreign rw - fuse http://example.org rw\n"
assert d.ownmounts(raw)=={"/home/me/My Drive":("fuse.rclone","10","0:22"),"/dav":("fuse","12","0:25")}
assert d.permitted_fstab(f"{base} /home/me/My\\040Drive davfs user,noauto 0 0","/home/me/My Drive")
assert not d.permitted_fstab(f"{base} /mnt/x davfs defaults 0 0","/mnt/x")
assert not d.permitted_fstab("http://other /mnt/x davfs user 0 0","/mnt/x")

def user():
    return patch.object(d.os,"getuid",return_value=1000,create=True)

def state(kind="private",scope="1:n1",caps={"drive:share","drive:access"}):
    return kind,scope,caps

# No CLI status/list/mutation: real API requests have exact statuses and values.
status=json.dumps({"BackendState":"Running","Self":{"UserID":1,"ID":"n1","CapMap":{"drive:share":[]}}}).encode()
with patch.object(d,"backend",return_value="private"),patch.object(d,"local_request",side_effect=[status,b"[]",status]) as req:
    kind,scope,current,_,caps=d.local_snapshot()
    assert (kind,scope,current,caps)==("private","1:n1",{},{"drive:share"})
    assert [x.args[1:3] for x in req.call_args_list]==[("GET","/localapi/v0/status?peers=false"),("GET",d.SHARES_PATH),("GET","/localapi/v0/status?peers=false")]
with patch.object(d,"backend",return_value="official"),patch.object(d,"local_request") as called:
    try:d.mutate("private","1:n1","stop","docs",None,{})
    except ValueError:pass
    else:raise AssertionError("stale backend")
    called.assert_not_called()
with patch.object(d,"backend",return_value="private"),patch.object(d,"local_request",return_value=status) as called:
    try:d.mutate("private","9:other","stop","docs",None,{})
    except ValueError:pass
    else:raise AssertionError("stale account")
    assert all(x.args[1]=="GET" for x in called.call_args_list)
for operation, name, value, shown, expected in [
    ("add","docs","/tmp/资料",{},("PUT",201,{"name":"docs","path":"/tmp/资料"})),
    ("rename","docs","new",{"docs":("/old","user")},("POST",204,["docs","new"])),
    ("stop","docs",None,{"docs":("/old","user")},("DELETE",204,"docs"))]:
    with patch.object(d,"checked_state",return_value=state()),patch.object(d,"list_shares",return_value=shown),patch.object(d,"local_request") as call:
        d.mutate("private","1:n1",operation,name,value,shown)
        a=call.call_args.args
        assert (a[1],a[4])==expected[:2] and a[2]==d.SHARES_PATH
        body=a[3].decode()
        assert (body if a[1]=="DELETE" else json.loads(body))==expected[2]
with tempfile.TemporaryDirectory() as tmp,user(),patch.object(d,"local_snapshot",return_value=("private","1:n1",{},"",{"drive:share"})),patch.object(d,"checked_state",return_value=state()),patch.object(d,"ask",side_effect=["add",None]),patch.object(d,"dialog",return_value=tmp),patch.object(d,"share_name",return_value="docs"),patch.object(d,"confirm",return_value=True),patch.object(d,"mutate") as calls:
    d.main()
    calls.assert_called_once_with("private","1:n1","add","docs",str(Path(tmp).resolve()),{})
with user(),patch.object(d,"local_snapshot",return_value=(None,None,{},"",None)),patch.object(d,"ask",side_effect=["advanced",None]),patch.object(d,"shell") as called:
    d.main();called.assert_not_called()
# Exercise actual Unix socket framing against an isolated local fixture.
if d.os.name!="nt":
    import socket
    import threading
    with tempfile.TemporaryDirectory() as tmp:
        address=str(Path(tmp)/"local.sock")
        server=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
        server.bind(address);server.listen(1);server.settimeout(5)
        requests=[]
        def serve():
            try:
                for response in [(200,b'[{"name":"docs","path":"/demo"}]'),(201,b"")]:
                    conn,_=server.accept()
                    with conn:
                        conn.settimeout(5);stream=conn.makefile("rb")
                        line=stream.readline().decode("ascii").strip();headers={}
                        while True:
                            field=stream.readline()
                            if field==b"\r\n":break
                            if not field:raise ValueError("Incomplete request")
                            key,val=field.decode("ascii").split(":",1);headers[key.lower()]=val.strip()
                        raw=stream.read(int(headers.get("content-length","0")))
                        requests.append((line,headers,raw))
                        code,body=response
                        conn.sendall(f"HTTP/1.1 {code} OK\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode()+body)
            finally:server.close()
        thread=threading.Thread(target=serve,daemon=True);thread.start()
        with patch.dict(d.SOCKETS,{"private":address}),patch.object(d,"local_request",real_local_request):
            assert d.list_shares("private")=={"docs":("/demo","")}
            assert d.local_request("private","PUT",d.SHARES_PATH,b'{"name":"new","path":"/demo"}',201)==b""
        thread.join(5);assert not thread.is_alive()
        assert len(requests)==2
        assert requests[0][0]=="GET /localapi/v0/drive/shares HTTP/1.1"
        assert requests[0][1]["host"]=="local-tailscaled.sock"
        assert requests[1][0]=="PUT /localapi/v0/drive/shares HTTP/1.1" and json.loads(requests[1][2])["name"]=="new"
print("PASS Linux Taildrive LocalAPI, scoped actions and mount ownership")

class LocalList:
    def __init__(self,frames):
        self.stdin=StringIO();self.stdout=StringIO(frames)
    def __enter__(self):return self
    def __exit__(self,*args):pass
    def poll(self):return 0

for frames,selections,opened in [
    ("list 1\nNetwork\nnet\nlist 1\nComputer\npc\nlist 1\nFolder\nmovie films\nopen 0\n/net/pc/movie films\n",["0","0","0"],True),
    ("empty 0\nNo visible shares\n",[],False),("error 0\nAccess denied\n",[],False)]:
    with patch.object(d.subprocess,"Popen",return_value=LocalList(frames)),patch.object(d,"identity",return_value="1:n1"),patch.object(d,"menu",side_effect=selections),patch.object(d,"info"),patch.object(d,"shell") as call:
        d.browse("private","1:n1")
        if opened:call.assert_called_once_with(["/usr/bin/gio","open","dav://100.100.100.100:8080/net/pc/movie%20films/"])
        else:call.assert_not_called()
for caps,blocked in [(None,True),(set(),True),({"drive:access"},False)]:
    with user(),patch.object(d,"local_snapshot",return_value=("official","1:n1",{},"",caps)),patch.object(d,"ask",side_effect=["browse",None]) as choose,patch.object(d,"checked_state",return_value=state("official",caps=caps)),patch.object(d,"shell") as external,patch.object(d,"browse") as browse:
        d.main()
        assert browse.called!=blocked
        assert choose.call_args.args[1]==""
        if blocked:assert choose.call_args.args==("unavailable" if caps is None else "setup","",[])
        external.assert_not_called()
with user(),patch.object(d,"local_snapshot",return_value=(None,None,{},"",None)),patch.object(d,"ask",side_effect=["console",None]),patch.object(d,"backend") as service,patch.object(d,"shell") as external:
    d.main();external.assert_called_once_with(["/usr/bin/gio","open","https://console.tailscale.com/admin/acls/file"]);service.assert_not_called()
print("PASS Linux browse, scoped actions, inline setup and explicit console navigation")

# A row cannot be altered after its path or access username changes.
shown={"sample":("/old","user")}
for latest in [{"sample":("/new","user")},{"sample":("/old","other")},{}]:
    with patch.object(d,"checked_state",return_value=state()),patch.object(d,"list_shares",return_value=latest),patch.object(d,"local_request") as calls:
        try:d.mutate("private","1:n1","stop","sample",None,shown)
        except ValueError:pass
        else:raise AssertionError("stale selected row")
        calls.assert_not_called()
for caps,mode in ((set(),"setup"),(None,"unavailable"),({"drive:access"},"workspace-remote"),({"drive:share"},"workspace-local"),({"drive:access","drive:share"},"workspace")):
    with user(),patch.object(d,"local_snapshot",return_value=("private","fixture",{},"",caps)),patch.object(d,"ask",return_value=None) as ask:
        d.main();assert ask.call_args.args[0]==mode
with user(),patch.object(d,"local_snapshot",side_effect=ValueError("Temporary read failure")),patch.object(d,"ask",return_value=None) as ask:
    d.main();ask.assert_called_once_with("unavailable","",[])
print("PASS Taildrive capabilities and transient read errors do not select setup")
