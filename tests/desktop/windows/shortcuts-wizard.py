from pathlib import Path
import os,sys,time,uuid,ctypes
import ctypes.wintypes as wt
from support import ROOT, require_dedicated
require_dedicated()
import win32api,win32con,win32gui,win32ui,win32process,win32event
from PIL import Image
exe=Path(sys.argv[1]).resolve()
assert exe.name=='fixture.exe' and exe.parent.name.startswith('windows-setup-') and exe.parent.parent==(ROOT/'build/work/tests').resolve()
filename=sys.argv[2]
mode=sys.argv[3] if len(sys.argv)>3 else 'preview'
finish=sys.argv[4] if len(sys.argv)>4 else 'open'
initial=sys.argv[6] if len(sys.argv)>6 else 'none'
name='TailNovaSetupTest'+uuid.uuid4().hex
u=ctypes.WinDLL('user32',use_last_error=True)
u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
u.CreateDesktopW.argtypes=(wt.LPCWSTR,wt.LPCWSTR,wt.LPVOID,wt.DWORD,wt.DWORD,wt.LPVOID)
u.CreateDesktopW.restype=wt.HANDLE
u.CloseDesktop.argtypes=[wt.HANDLE]
desk=u.CreateDesktopW(name,None,None,0,0x1ff,None)
assert desk,ctypes.get_last_error()
CALLBACK=ctypes.WINFUNCTYPE(wt.BOOL,wt.HWND,wt.LPARAM)
u.EnumDesktopWindows.argtypes=[wt.HANDLE,CALLBACK,wt.LPARAM]
u.PrintWindow.argtypes=[wt.HWND,wt.HDC,wt.UINT]
def roots():
    hwnds=[]
    def cb(h,par):
        if win32gui.GetClassName(h)=='#32770' and win32gui.IsWindowVisible(h): hwnds.append(h)
        return True
    u.EnumDesktopWindows(desk,CALLBACK(cb),0)
    return hwnds
def controls(win):
    data=[]
    def cb(h,_):
        if win32gui.IsWindowVisible(h):
            n=win32gui.SendMessage(h,win32con.WM_GETTEXTLENGTH,0,0)
            buf=ctypes.create_unicode_buffer(min(n+2,8192))
            u.SendMessageW(wt.HWND(h),win32con.WM_GETTEXT,len(buf),ctypes.byref(buf))
            text=buf.value
            if text: data.append((h,text))
    win32gui.EnumChildWindows(win,cb,None)
    return data
def readpage(test,timeout=80):
    t=time.monotonic()+timeout
    while time.monotonic()<t:
        for w in roots():
            ctrls=controls(w)
            if any(test(s) for _,s in ctrls):return w,ctrls
        if win32event.WaitForSingleObject(proc,0)==0: break
        time.sleep(.2)
    raise RuntimeError('Wizard state not reached: '+str([(win32gui.GetWindowText(w),[(win32gui.GetDlgCtrlID(h),s) for h,s in controls(w)]) for w in roots()]))
def assert_plain(w):
    artwork=[]
    def cb(h,_):
        if win32gui.IsWindowVisible(h) and win32gui.GetClassName(h)=='Static':
            style=win32gui.GetWindowLong(h,win32con.GWL_STYLE)&0x1f
            if style in (3,14,15):artwork.append((win32gui.GetDlgCtrlID(h),style)) # icon, bitmap, metafile
    win32gui.EnumChildWindows(w,cb,None)
    assert not artwork,('unexpected decorative artwork',artwork)
def check_column(w,handles):
    # Real dialog/font metrics, not assumed pixel positions. DrawText checks
    # wrapping for each full label, including translated or conditional text.
    rects=[win32gui.GetWindowRect(h) for h in handles]
    assert max(r[0] for r in rects)-min(r[0] for r in rects)<=2,rects
    assert all(a[3]<=b[1] for a,b in zip(rects,rects[1:])),rects
    bounds=win32gui.GetWindowRect(w)
    for h,r in zip(handles,rects):
        assert bounds[0]<=r[0]<r[2]<=bounds[2] and bounds[1]<=r[1]<r[3]<=bounds[3],(bounds,r)
        if win32gui.GetClassName(h)!='Static':continue
        dc=win32gui.GetDC(h)
        try:
            font=win32gui.SendMessage(h,win32con.WM_GETFONT,0,0)
            old=win32gui.SelectObject(dc,font) if font else None
            text=win32gui.GetWindowText(h) or next(s for k,s in controls(w) if k==h)
            needed=wt.RECT(0,0,r[2]-r[0],0)
            assert u.DrawTextW(wt.HDC(dc),text,len(text),ctypes.byref(needed),0x400|0x10|0x800)
            assert needed.bottom<=r[3]-r[1]+1,('text overflow',text,r,needed.bottom)
            if old:win32gui.SelectObject(dc,old)
        finally:win32gui.ReleaseDC(h,dc)

def capture(w,file):
    # The dialog is hosted on a private desktop; wait for the first paint after
    # WM_SHOWWINDOW, then synchronously draw every child before PrintWindow.
    time.sleep(.35)
    win32gui.RedrawWindow(w,None,None,win32con.RDW_INVALIDATE|win32con.RDW_UPDATENOW|win32con.RDW_ALLCHILDREN|win32con.RDW_FRAME)
    a,b,c,d=win32gui.GetWindowRect(w); width,height=c-a,d-b
    dc=win32gui.GetWindowDC(w); src=win32ui.CreateDCFromHandle(dc)
    mem=src.CreateCompatibleDC(); bmp=win32ui.CreateBitmap();bmp.CreateCompatibleBitmap(src,width,height)
    prev=mem.SelectObject(bmp)
    assert u.PrintWindow(w,mem.GetSafeHdc(),2)
    im=Image.frombuffer('RGB',(width,height),bmp.GetBitmapBits(True),'raw','BGRX',0,1)
    im.save(file)
    mem.SelectObject(prev);mem.DeleteDC();win32gui.ReleaseDC(w,dc);win32gui.DeleteObject(bmp.GetHandle())
si=win32process.STARTUPINFO();si.lpDesktop=name
env=dict(os.environ)
proc=None
try:
    proc,thr,pid,tid=win32process.CreateProcess(str(exe),'"'+str(exe)+'"',None,None,False,0,env,str(exe.parent),si)
    thr.Close()
    zh='安装 TailNova'; en='Install TailNova'
    w,ct=readpage(lambda s:s in (zh,en))
    labels={s:h for h,s in ct}; cn=zh in labels
    language=os.environ.get('TN_WIZARD_TEST_LANG')
    if language:assert cn==(language=='2052')
    shared=os.environ.get('TN_WIZARD_TEST_SERVICE','Official')=='Official'
    network='网络服务' if cn else 'Network service'
    meta=next(s for s in labels if s.startswith('Windows ') and ' · ' in s)
    assert meta.count('1.0.0')==1
    content=next(s for s in labels if s.startswith(('在 Windows','Send text')))
    policy=next(s for s in labels if s.startswith(('官方 Tailscale 正在运行','Tailscale is running','官方 Tailscale 未运行','When Tailscale is not running')))
    assert shared==(policy.startswith(('官方 Tailscale 正在运行','Tailscale is running')))
    blocks=[labels['设备间传送' if cn else 'Send between devices'],labels[content],labels[network],labels[policy]]
    check_column(w,blocks)
    assert_plain(w);capture(w,filename)
    win32gui.PostMessage(win32gui.GetDlgItem(w,1),win32con.BM_CLICK,0,0)
    w,ct=readpage(lambda s:s in ('创建桌面快捷方式','Create a desktop shortcut'))
    assert_plain(w)
    boxes=[(h,s) for h,s in ct if win32gui.GetClassName(h)=='Button' and
           (win32gui.GetWindowLong(h,win32con.GWL_STYLE)&0xf) in (2,3,5,6)]
    assert [s for _,s in boxes] in (['添加到开始菜单（可用时固定）','创建桌面快捷方式'],['Add to the Start menu (pin if available)','Create a desktop shortcut']),boxes
    pin,db=[h for h,_ in boxes]
    checked=lambda h:win32gui.SendMessage(h,win32con.BM_GETCHECK,0,0)
    assert (checked(pin),checked(db))==(int(initial in ('pin','both')),int(initial in ('desktop','both')))
    assert all(win32gui.IsWindowEnabled(h) for h in (pin,db))
    check_column(w,[pin,db]);capture(w,str(Path(filename).with_name('shortcuts.png')))
    if mode in ('none','pin','desktop','both'):
        for h in (pin,db):
            if checked(h):win32gui.SendMessage(h,win32con.BM_CLICK,0,0)
        # Walk every pair on the actual page, then install the chosen pair.
        for h,expected in ((pin,(1,0)),(db,(1,1)),(pin,(0,1)),(db,(0,0))):
            win32gui.SendMessage(h,win32con.BM_CLICK,0,0)
            assert (checked(pin),checked(db))==expected
        if mode in ('pin','both'):win32gui.SendMessage(pin,win32con.BM_CLICK,0,0)
        if mode in ('desktop','both'):win32gui.SendMessage(db,win32con.BM_CLICK,0,0)
        win32gui.PostMessage(win32gui.GetDlgItem(w,1),win32con.BM_CLICK,0,0)
        w,ct=readpage(lambda s:s in ('正在安装 TailNova','Installing TailNova'))
        stages=('正在准备应用文件…','正在配置网络服务…','正在完成安装…',
                'Preparing application files…','Setting up the network service…','Finishing installation…')
        w,ct=readpage(lambda s:s in stages)
        assert not any('\\' in s or '.exe' in s or '.ps1' in s for _,s in ct),ct
        assert_plain(w);capture(w,str(Path(filename).with_name('progress.png')))
        w,ct=readpage(lambda s:s in ('TailNova 已安装','TailNova is installed'))
        assert_plain(w)
        page='\\n'.join(label for _,label in ct); labels={s:h for h,s in ct}
        assert ('正在使用官方' in page or 'using the official Tailscale service' in page)==shared, page
        assert ('网络服务已启动' in page or 'TailNova network service is running' in page)==(not shared), page
        text=next(s for s in labels if s.startswith(('TailNova 正在使用','TailNova is using','TailNova 网络','The TailNova network')))
        blocks=[labels[network],labels[text]]
        assert not any(term in page.lower() for term in ('快捷方式','固定','开始菜单','shortcut','pinned','start menu')),page
        check_column(w,blocks)
        primary=win32gui.GetDlgItem(w,1);secondary=win32gui.GetDlgItem(w,2)
        assert dict(ct)[primary]==('打开' if cn else 'Open')
        assert dict(ct)[secondary]==('关闭' if cn else 'Close') and win32gui.IsWindowEnabled(secondary)
        capture(w,str(Path(filename).with_name('finish.png')))
        if finish=='x':win32gui.PostMessage(w,win32con.WM_CLOSE,0,0)
        else:win32gui.PostMessage(primary if finish=='open' else secondary,win32con.BM_CLICK,0,0)
        assert win32event.WaitForSingleObject(proc,12000)==0,[(win32gui.GetWindowText(x),controls(x)) for x in roots()]
    else:
        win32gui.PostMessage(w,win32con.WM_CLOSE,0,0)
finally:
    if proc and win32event.WaitForSingleObject(proc,3000)!=0:
        win32process.TerminateProcess(proc,0)
        win32event.WaitForSingleObject(proc,3000)
    if proc:proc.Close()
    u.CloseDesktop(desk)
