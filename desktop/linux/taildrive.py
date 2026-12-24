#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""Taildrive manager. All subprocess arguments are literal; never runs as root."""
import os
import base64
import sys
import json
import re
import subprocess
import http.client
import socket
from pathlib import Path
from urllib.parse import quote

BASE = "http://100.100.100.100:8080"
DEV = "TailNova-Taildrive"
RCLONE = "/usr/bin/rclone"
BACKEND = "/usr/lib/tailnova/tailnova-backend"
SOCKETS = {"official": "/run/tailscale/tailscaled.sock", "private": "/run/tailnova-core/tailscaled.sock"}
ZH = os.getenv("LC_ALL", os.getenv("LC_MESSAGES", os.getenv("LANG", ""))).lower().startswith("zh")
def tr(zh, en): return zh if ZH else en
def shell(args, timeout=20):
    env=None
    if args[0]==RCLONE:
        # Do not send credentials from an unrelated rclone config or a proxy.
        env={k:v for k,v in os.environ.items() if not k.startswith("RCLONE_") and k.lower() not in ("http_proxy","https_proxy","all_proxy")}
    try: p = subprocess.run(args,env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout, text=True, errors="replace")
    except (OSError, subprocess.TimeoutExpired) as e: raise ValueError(str(e)) from e
    if p.returncode: raise ValueError((p.stdout.strip() or tr("操作失败","Operation failed"))[:1200])
    return p.stdout.rstrip("\r\n")
def ask(kind,title,choices=()):
    # Private parent/child pipe. Each form has one reply; data never becomes a command.
    fields=[title,*choices]
    frame="\t".join([kind,*(base64.b64encode(t.encode()).decode() for t in fields)])
    print(frame,flush=True)
    reply=sys.stdin.buffer.readline(65538)
    if not reply:raise SystemExit(0)
    if len(reply)>65536 or not reply.endswith(b"\n"):raise SystemExit("Invalid UI reply")
    reply=reply[:-1]
    if reply==b"-":return None
    try:return base64.b64decode(reply,validate=True).decode()
    except (ValueError,UnicodeError):raise SystemExit("Invalid UI reply")


def dialog(*args):
    if "--file-selection" in args:
        # OS folder picker only. TailNova navigation, text entry and confirms stay inline.
        p=subprocess.run(["/usr/bin/zenity","--title=TailNova · Taildrive",*args],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,text=True)
        return p.stdout.rstrip("\r\n") if p.returncode==0 else None
    if "--entry" in args:return ask("entry",next(x[7:] for x in args if x.startswith("--text=")))
    raise ValueError("Unsupported form")

def info(text):ask("info",text)
def confirm(text):return ask("confirm",text)=="yes"
def menu(title,choices):
    if not choices:return None
    answer=ask("menu",title,[label for _,label in choices])
    if answer is None:return None
    if not answer.isascii() or not answer.isdecimal() or int(answer)>=len(choices):raise ValueError("Invalid menu choice")
    return choices[int(answer)][0]

def backend():
    kind=shell([BACKEND]).strip()
    if kind not in SOCKETS:raise ValueError(tr("当前网络服务不可用。","Network service unavailable."))
    return kind

class LocalHTTP(http.client.HTTPConnection):
    def __init__(self,path):
        super().__init__("local-tailscaled.sock",timeout=5)
        self.path=path
    def connect(self):
        self.sock=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
        self.sock.settimeout(self.timeout)
        try:self.sock.connect(self.path)
        except BaseException:
            self.sock.close();self.sock=None;raise

def local_request(kind,method,path,body=None,expected=200,limit=32*1024*1024):
    # No TCP, proxy, environment socket override or elevated caller.
    conn=LocalHTTP(SOCKETS[kind])
    try:
        headers={"Connection":"close"}
        if body is not None:headers["Content-Type"]="application/json" if method!="DELETE" else "text/plain; charset=utf-8"
        conn.request(method,path,body=body,headers=headers)
        response=conn.getresponse()
        raw=response.read(limit+1)
        if len(raw)>limit:raise ValueError("LocalAPI response too large")
        if response.status!=expected:
            raise ValueError(raw[:1200].decode("utf-8","replace").strip() or
                tr("Taildrive 请求失败。","Taildrive request failed.")+" ("+str(response.status)+")")
        return raw
    except http.client.HTTPException as e:
        raise ValueError("LocalAPI: "+str(e)) from e
    finally:conn.close()

def decode_json(raw):
    def unique_dict(pairs):
        out={}
        for key,value in pairs:
            if key in out:raise ValueError("Duplicate LocalAPI field")
            out[key]=value
        return out
    return json.loads(raw,object_pairs_hook=unique_dict)

def checked_state(kind=None,scope=None,permission=None):
    current=backend()
    if kind is not None and current!=kind:
        raise ValueError(tr("连接已切换，请刷新。","Connection changed. Refresh first."))
    st=decode_json(local_request(current,"GET","/localapi/v0/status?peers=false"))
    if not isinstance(st,dict):raise ValueError("Invalid LocalAPI status")
    me=st.get("Self") or {}
    if not isinstance(me,dict):raise ValueError("Invalid LocalAPI self")
    uid,node=me.get("UserID"),me.get("ID")
    if (st.get("BackendState")!="Running" or type(uid)!=int or uid<=0 or
            not isinstance(node,str) or not re.fullmatch(r"[A-Za-z0-9_-]{1,96}",node)):
        raise ValueError(tr("请先连接 Tailnet。","Connect to your tailnet first."))
    identity=f"{uid}:{node}"
    if scope is not None and identity!=scope:
        raise ValueError(tr("账号已切换，请刷新。","Account changed. Refresh first."))
    capmap=me.get("CapMap")
    caps=set(capmap) if isinstance(capmap,dict) else None
    if permission and (caps is None or permission not in caps):
        raise ValueError(tr("无法确认本机 Taildrive 所需权限。","Required Taildrive permission is not confirmed."))
    return current,identity,caps

def identity(kind):
    return checked_state(kind,permission="drive:access")[1]

SHARES_PATH="/localapi/v0/drive/shares"

def shares(raw):
    payload=decode_json(raw)
    if payload is None:return {}
    if not isinstance(payload,list) or len(payload)>100000:raise ValueError("Invalid share list")
    out={}
    for item in payload:
        if not isinstance(item,dict):raise ValueError("Invalid share row")
        name,path,who=item.get("name"),item.get("path"),item.get("who","")
        if (not isinstance(name,str) or not good_name(name) or name in out or
                not isinstance(path,str) or not path or "\0" in path or
                not isinstance(who,str) or "\0" in who):raise ValueError("Invalid share row")
        path.encode("utf-8");who.encode("utf-8")
        out[name]=(path,who)
    return out

def list_shares(kind):
    return shares(local_request(kind,"GET",SHARES_PATH,limit=4*1024*1024))

def mutate(kind,scope,action,name,value,current):
    # Validate after all picker/entry/confirmation operations, immediately
    # before mutation. A changed source/share is never silently overwritten.
    checked_state(kind,scope,"drive:share")
    latest=list_shares(kind)
    if action!="add" and (name not in latest or latest[name]!=current.get(name)):
        raise ValueError(tr("共享已变更，请刷新。","Share changed. Refresh first."))
    if action in ("add","rename"):
        target=name if action=="add" else value
        if target in latest:raise ValueError(tr("此名称已经被使用。","This name is already shared."))
    checked_state(kind,scope,"drive:share")
    if action=="add":
        body=json.dumps({"name":name,"path":value},ensure_ascii=False).encode()
        local_request(kind,"PUT",SHARES_PATH,body,201,4096)
    elif action=="rename":
        body=json.dumps([name,value],ensure_ascii=False).encode()
        local_request(kind,"POST",SHARES_PATH,body,204,4096)
    elif action=="stop":
        local_request(kind,"DELETE",SHARES_PATH,name.encode(),204,4096)
    else:raise ValueError("Invalid share action")

def good_name(n):return bool(n and len(n)<=128 and n==n.strip() and re.fullmatch(r"[a-z0-9_() ]+",n))
def share_name():
    n=dialog("--entry","--text="+tr("共享名称：小写英文字母、数字、空格、下划线或括号","Share name: lowercase letters, digits, spaces, underscores or parentheses"))
    if n is not None and not good_name(n):raise ValueError(tr("名称格式无效。","Invalid share name."))
    return n
def unesc(s):return re.sub(r"\\([0-7]{3})",lambda m:chr(int(m[1],8)),s)
def ownmounts(content):
    out={}
    for row in content.splitlines():
        pre,sep,post=row.partition(" - "); a,b=pre.split(),post.split()
        if not sep or len(a)<5 or len(b)<2:continue
        typ,src=b[0],unesc(b[1])
        if (typ=="fuse.rclone" and src==DEV) or (typ in ("davfs","davfs2","fuse","fuse.davfs","fuse.davfs2") and src.rstrip("/")==BASE):
            out[unesc(a[4])]=(typ,a[0],a[2])  # reject replacement mounts, even of the same type
    return out
def permitted_fstab(content,target):
    for line in content.splitlines():
        f=line.strip().split()
        if len(f)>=4 and f[0].rstrip("/")==BASE and unesc(f[1])==target and f[2] in ("davfs","davfs2") and {"user","users"}.intersection(f[3].split(",")):return True
    return False
def mounts():return ownmounts(Path("/proc/self/mountinfo").read_text())
def mount(kind,scope):
    checked_state(kind,scope,"drive:access")
    folder=dialog("--file-selection","--directory","--filename="+str(Path.home())+"/","--title="+tr("选择空的挂载目录","Choose an empty mount directory"))
    if not folder:return
    p=Path(folder).resolve(strict=True);target=str(p)
    if not p.is_dir() or p.is_mount() or any(p.iterdir()) or p.stat().st_uid!=os.getuid():raise ValueError(tr("请选择当前用户拥有的空目录。","Choose an empty directory owned by your user."))
    if not confirm(tr("将整个 Taildrive 挂载到：","Mount the entire Taildrive at:")+"\n"+target):return
    checked_state(kind,scope,"drive:access")
    if Path("/etc/fstab").exists() and permitted_fstab(Path("/etc/fstab").read_text(),target):shell(["/usr/bin/mount","--",target],30)
    elif Path(RCLONE).is_file() and Path("/dev/fuse").exists():
        shell([RCLONE,"mount",":webdav:",target,"--config","/dev/null","--webdav-url",BASE,"--webdav-vendor","other","--devname",DEV,"--daemon","--vfs-cache-mode","off"],65)
    else:raise ValueError(tr("需要可用的 rclone 和 FUSE，或管理员预先配置的 davfs2 用户挂载项。未更改系统设置。","Install rclone and FUSE, or ask an administrator to configure a davfs2 user mount. No system settings were changed."))
    if target not in mounts():raise ValueError(tr("系统尚未确认挂载。","The system has not confirmed the mount."))
    info(tr("已挂载到：","Mounted at:")+" "+target)
CONSOLE="https://console.tailscale.com/admin/acls/file"
def browse(kind,scope):
    path=[]
    with subprocess.Popen(["/usr/lib/tailnova/tailnova-update","--tailnova-drive-folders","zh" if ZH else "en"],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,encoding="utf-8",text=True) as p:
        try:
            def line():
                s=p.stdout.readline(8192)
                if not s.endswith("\n"):raise ValueError(tr("未能读取共享目录。","Could not read shared folders."))
                return s.rstrip("\r\n")
            while True:
                k,n=line().split();n=int(n)
                if not 0<=n<=512:raise ValueError("Invalid folder list")
                label=line();opts=[line() for _ in range(n)]
                if identity(kind)!=scope:raise ValueError(tr("账号已切换，请刷新。","Account changed. Refresh first."))
                if k in ("empty","error"):info(label);return
                if k=="open":
                    if len(path)!=3 or label!="/"+"/".join(path):raise ValueError("Invalid folder selection")
                    shell(["/usr/bin/gio","open","dav://100.100.100.100:8080"+quote(label,safe="/")+"/"]);return
                if k!="list":raise ValueError("Invalid folder list")
                options=([(str(i),str(i+1)+".  "+v) for i,v in enumerate(opts)])
                if path: options.append(("back",tr("← 返回","← Back")))
                v=menu(label,options)
                if v is None:return
                if v=="back" and path:path.pop()
                elif v.isdigit() and 0<=int(v)<len(opts):path.append(opts[int(v)])
                else:return
                p.stdin.write(v+"\n");p.stdin.flush()
        finally:
            if p.poll() is None:p.kill()

def local_snapshot():
    """One state read and one shares read, with scope checked before displaying rows."""
    kind,scope,caps=checked_state()
    if caps is None or "drive:share" not in caps:
        return kind,scope,{},"",caps
    try:current=list_shares(kind)
    except (OSError,ValueError,TypeError) as e:
        checked_state(kind,scope,"drive:share")
        return kind,scope,{},str(e),caps
    _,_,caps=checked_state(kind,scope,"drive:share")
    return kind,scope,current,("" if current else tr("尚未共享任何文件夹","No folders shared yet")),caps

def main():
    if os.getuid()==0:raise SystemExit("Start TailNova as your desktop user.")
    note=""
    while True:
        try:
            shown_kind,shown_scope,current,message,caps=local_snapshot()
        except (OSError,ValueError,TypeError) as e:
            shown_kind,shown_scope,current,message,caps=None,None,{},str(e),None
        names=list(current)
        fields=[note,message,*[t for n in names for t in (n,current[n][0])]]
        can_share="drive:share" in (caps or ())
        can_access="drive:access" in (caps or ())
        # A missing capability map or failed status query is not proof that
        # Taildrive is disabled. Only an explicit capability map can show setup.
        mode=("unavailable" if caps is None else "workspace" if can_access and can_share else
              "workspace-local" if can_share else "workspace-remote" if can_access else "setup")
        action=ask(mode,"",fields if mode.startswith("workspace") else [])
        note=""
        if action is None:return
        if action=="refresh":continue
        try:
            selected=None
            if ":" in action:
                action,_,index=action.partition(":")
                if action not in ("rename","stop") or not index.isascii() or not index.isdecimal() or int(index)>=len(names):continue
                selected=names[int(index)]
            elif action not in ("add","browse","advanced","console"):continue
            if action=="console":
                shell(["/usr/bin/gio","open",CONSOLE]);continue
            if mode in ("setup","unavailable"):continue
            publishing=action in ("add","rename","stop")
            kind,scope,caps=checked_state(shown_kind,shown_scope,"drive:share" if publishing else "drive:access")
            if action=="advanced":
                action=menu(tr("挂载与断开","Mounts and connections"),[("mount",tr("挂载到空目录","Mount at an empty directory")),("open",tr("打开已挂载目录","Open a mounted directory")),("unmount",tr("断开挂载","Disconnect a mount"))])
                if not action:continue
            if action in ("open","unmount"):
                checked_state(kind,scope,"drive:access")
                found=mounts()
                if not found:info(tr("没有 Taildrive 挂载。","No Taildrive mounts."));continue
                p=menu(tr("选择挂载目录","Choose a mount"),[(k,k) for k in found])
                if p not in found:continue
                if action=="open":
                    checked_state(kind,scope,"drive:access");subprocess.Popen(["/usr/bin/gio","open",Path(p).as_uri()]);continue
                if not confirm(tr("仅卸载本机挂载，不会停止远端共享：","Unmount locally without stopping the remote share:")+"\n"+p):continue
                checked_state(kind,scope,"drive:access")
                if mounts().get(p)!=found[p]:raise ValueError(tr("挂载已变更。","Mount changed."))
                if found[p][0]=="fuse.rclone":
                    prog=next((str(x) for x in (Path("/usr/bin/fusermount3"),Path("/usr/bin/fusermount")) if x.is_file()),None)
                    if not prog:raise ValueError("fusermount is unavailable")
                    shell([prog,"-u","--",p])
                else:shell(["/usr/bin/umount","--",p])
                continue
            if action=="browse":browse(kind,scope);continue
            if action=="mount":mount(kind,scope);continue
            if action=="add":
                folder=dialog("--file-selection","--directory","--title="+tr("选择要共享的目录","Choose a directory to share"))
                if not folder:continue
                n=share_name()
                if n is None:continue
                if confirm(tr("共享以下目录？哪些设备能查看或修改取决于网络管理员设置的权限，本机无法列出完整名单。","Share this folder? The network administrator sets who can view or edit it. This device cannot list every permitted recipient.")+"\n"+folder+"\n→ "+n):
                    directory=Path(folder).resolve(strict=True)
                    if not directory.is_dir():raise ValueError(tr("请选择本地文件夹。","Choose a local folder."))
                    mutate(kind,scope,"add",n,str(directory),current)
            elif action=="rename":
                n=share_name()
                if n is not None:mutate(kind,scope,"rename",selected,n,current)
            elif action=="stop" and confirm(tr("停止共享但保留文件：","Stop sharing but keep files:")+" "+selected):
                mutate(kind,scope,"stop",selected,None,current)
        except (ValueError,OSError,TypeError) as e:info(str(e))
if __name__=="__main__":main()
