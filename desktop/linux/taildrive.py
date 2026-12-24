#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""Taildrive manager. All subprocess arguments are literal; never runs as root."""
import os
import base64
import sys
import json
import re
import subprocess
from pathlib import Path
from urllib.parse import quote

BASE = "http://100.100.100.100:8080"
DEV = "TailNova-Taildrive"
RCLONE = "/usr/bin/rclone"
BACKEND = "/usr/lib/tailnova/tailnova-backend"
CLIENTS = {"official": "/usr/bin/tailscale", "private": "/usr/lib/tailnova/core/tailscale"}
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
    if kind not in CLIENTS:raise ValueError(tr("当前网络服务不可用。","Network service unavailable."))
    return kind
def identity(kind):
    if backend()!=kind:raise ValueError(tr("网络服务已切换。","Backend changed."))
    status=json.loads(shell([CLIENTS[kind],"status","--json"])); me=status.get("Self") or {}
    if status.get("BackendState")!="Running" or not me.get("ID"):raise ValueError(tr("请先连接 Tailnet。","Connect to your tailnet first."))
    return str(me.get("UserID",""))+":"+str(me["ID"])
def drive(kind,*args,scope=None):
    if scope is not None and identity(kind)!=scope:raise ValueError(tr("账号已切换，请刷新。","Account changed. Refresh first."))
    if backend()!=kind: raise ValueError(tr("网络服务已切换，请刷新后再试。","The backend changed. Refresh before trying again."))
    return shell([CLIENTS[kind],"drive",*args])
def shares(table):
    lines=table.splitlines()
    if len(lines)<2:raise ValueError(tr("无法读取共享列表。","Cannot read the share list."))
    m=re.fullmatch(r"(-{4,})    (-{4,})    -{2,}\s*",lines[1])
    if not m:raise ValueError(tr("无法识别共享列表格式。","Unrecognized share list format."))
    width=len(m[1]);start=width+4;end=start+len(m[2]);out={}
    for row in lines[2:]:
        name=row[:width].strip()
        if not good_name(name):raise ValueError(tr("共享名称格式无效。","Invalid share name."))
        if len(row)<end:raise ValueError("Incomplete Taildrive row")
        out[name]=(row[start:end].rstrip(" "),row[end:].strip())
    return out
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
    if backend()!=kind:raise ValueError(tr("网络服务已切换。","The backend changed."))
    folder=dialog("--file-selection","--directory","--filename="+str(Path.home())+"/","--title="+tr("选择空的挂载目录","Choose an empty mount directory"))
    if not folder:return
    p=Path(folder).resolve(strict=True);target=str(p)
    if not p.is_dir() or p.is_mount() or any(p.iterdir()) or p.stat().st_uid!=os.getuid():raise ValueError(tr("请选择当前用户拥有的空目录。","Choose an empty directory owned by your user."))
    if not confirm(tr("将整个 Taildrive 挂载到：","Mount the entire Taildrive at:")+"\n"+target):return
    if backend()!=kind:raise ValueError(tr("网络服务已切换。","The backend changed."))
    if identity(kind)!=scope:raise ValueError(tr("账号已切换。","Account changed."))
    if Path("/etc/fstab").exists() and permitted_fstab(Path("/etc/fstab").read_text(),target):shell(["/usr/bin/mount","--",target],30)
    elif Path(RCLONE).is_file() and Path("/dev/fuse").exists():
        shell([RCLONE,"mount",":webdav:",target,"--config","/dev/null","--webdav-url",BASE,"--webdav-vendor","other","--devname",DEV,"--daemon","--vfs-cache-mode","off"],65)
    else:raise ValueError(tr("需要可用的 rclone 和 FUSE，或管理员预先配置的 davfs2 用户挂载项。未更改系统设置。","Install rclone and FUSE, or ask an administrator to configure a davfs2 user mount. No system settings were changed."))
    if target not in mounts():raise ValueError(tr("系统尚未确认挂载。","The system has not confirmed the mount."))
    info(tr("已挂载到：","Mounted at:")+" "+target)
CONSOLE="https://console.tailscale.com/admin/acls/file"
def capabilities(kind,scope):
    if backend()!=kind:raise ValueError(tr("连接已切换，请重试。","Connection changed; retry."))
    st=json.loads(shell([CLIENTS[kind],"status","--json"]));me=st.get("Self") or {}
    if st.get("BackendState")!="Running" or str(me.get("UserID",""))+":"+str(me.get("ID",""))!=scope:raise ValueError(tr("连接已切换，请刷新。","Connection changed; refresh."))
    caps=me.get("CapMap")
    return set(caps) if isinstance(caps,dict) else None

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
    """Read status only. A row action is bound to this backend, account, name and displayed entry."""
    kind=backend();scope=identity(kind);caps=capabilities(kind,scope)
    if caps is None or "drive:share" not in caps:
        return kind,scope,{},"",caps
    try:current=shares(drive(kind,"list",scope=scope))
    except (OSError,ValueError,TypeError) as e:return kind,scope,{},str(e),caps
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
            if action=="advanced":
                action=menu(tr("挂载与断开","Mounts and connections"),[("mount",tr("挂载到空目录","Mount at an empty directory")),("open",tr("打开已挂载目录","Open a mounted directory")),("unmount",tr("断开挂载","Disconnect a mount"))])
                if not action:continue
            if action in ("open","unmount"):
                found=mounts()
                if not found:info(tr("没有 Taildrive 挂载。","No Taildrive mounts."));continue
                p=menu(tr("选择挂载目录","Choose a mount"),[(k,k) for k in found])
                if p not in found:continue
                if action=="open":subprocess.Popen(["/usr/bin/gio","open",Path(p).as_uri()]);continue
                if not confirm(tr("仅卸载本机挂载，不会停止远端共享：","Unmount locally without stopping the remote share:")+"\n"+p):continue
                if mounts().get(p)!=found[p]:raise ValueError(tr("挂载已变更。","Mount changed."))
                if found[p][0]=="fuse.rclone":
                    prog=next((str(x) for x in (Path("/usr/bin/fusermount3"),Path("/usr/bin/fusermount")) if x.is_file()),None)
                    if not prog:raise ValueError("fusermount is unavailable")
                    shell([prog,"-u","--",p])
                else:shell(["/usr/bin/umount","--",p])
                continue
            kind=backend()
            scope=identity(kind)
            caps=capabilities(kind,scope)
            publishing=action in ("add","rename","stop")
            if caps is not None and ("drive:share" if publishing else "drive:access") not in caps:
                note=(tr("本机尚未开通文件夹共享。","Sharing folders is not enabled on this PC.") if publishing else
                      tr("本机尚未开通共享访问。","Shared folder access is not enabled on this PC."))
                continue
            if action=="browse":browse(kind,scope);continue
            if action=="mount":mount(kind,scope);continue
            if selected is not None and (kind,scope)!=(shown_kind,shown_scope):
                raise ValueError(tr("账号或内核已切换，请刷新。","Account or backend changed. Refresh first."))
            latest=shares(drive(kind,"list",scope=scope))
            if selected is not None and (selected not in latest or latest[selected]!=current[selected]):
                raise ValueError(tr("共享已变更，请刷新。","Share changed. Refresh first."))
            if action=="add":
                folder=dialog("--file-selection","--directory","--title="+tr("选择要共享的目录","Choose a directory to share"))
                if not folder:continue
                n=share_name()
                if n is None:continue
                if n in latest:raise ValueError(tr("此名称已经被使用。","This name is already shared."))
                if confirm(tr("共享以下目录？哪些设备能查看或修改取决于网络管理员设置的权限，本机无法列出完整名单。","Share this folder? The network administrator sets who can view or edit it. This device cannot list every permitted recipient.")+"\n"+folder+"\n→ "+n):drive(kind,"share",n,str(Path(folder).resolve(strict=True)),scope=scope)
            elif action=="rename":
                n=share_name()
                if n is not None:
                    if n in latest:raise ValueError(tr("此名称已经被使用。","This name is already shared."))
                    drive(kind,"rename",selected,n,scope=scope)
            elif action=="stop" and confirm(tr("停止共享但保留文件：","Stop sharing but keep files:")+" "+selected):
                drive(kind,"unshare",selected,scope=scope)
        except (ValueError,OSError,TypeError) as e:info(str(e))
if __name__=="__main__":main()
