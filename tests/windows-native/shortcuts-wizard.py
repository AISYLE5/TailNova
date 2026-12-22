from pathlib import Path
import os,sys,time,uuid,ctypes
import ctypes.wintypes as wt
import win32api,win32con,win32gui,win32ui,win32process,win32event
from PIL import Image
exe=Path(sys.argv[1]).resolve()
assert exe.name=='fixture.exe' and exe.parent.name.startswith('windows-setup-')
filename=sys.argv[2]
mode=sys.argv[3] if len(sys.argv)>3 else 'preview'
finish=sys.argv[4] if len(sys.argv)>4 else 'open'
result=sys.argv[5] if len(sys.argv)>5 else 'unconfirmed'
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
    zh='使用TailNova传输文字、图片和文件。'; en='Use TailNova to transfer text, images and files.'
    w,ct=readpage(lambda s:s in (zh,en))
    labels={s:h for h,s in ct}; cn=zh in labels
    machine=next(s for s in labels if s in ('Windows x64','Windows ARM64'))
    lines=(['安装 TailNova',machine,'1.0.0',zh,'使用 TailNova 内置核心，Tailscale将保持停止并关闭自启。'] if cn else
           ['Install TailNova',machine,'1.0.0',en,'TailNova uses its built-in core. Tailscale will remain stopped with automatic startup disabled.'])
    rects=[win32gui.GetWindowRect(labels[s]) for s in lines]
    assert all(x[1]<y[1] for x,y in zip(rects,rects[1:])),rects
    assert_plain(w)
    capture(w,filename)
    print('Welcome: '+str([s for _,s in ct if 'Tailscale' in s]))
    win32gui.PostMessage(win32gui.GetDlgItem(w,1),win32con.BM_CLICK,0,0)
    w,ct=readpage(lambda s:'创建桌面快捷方式' in s or 'Create a desktop shortcut' in s)
    assert_plain(w)
    boxes=[(h,s) for h,s in ct if win32gui.GetClassName(h)=='Button' and
           (win32gui.GetWindowLong(h,win32con.GWL_STYLE)&0xf) in (2,3,5,6)]
    assert [s for _,s in boxes] in (['固定到开始菜单','创建桌面快捷方式'],['Pin to Start','Create a desktop shortcut']),boxes
    pin,db=[h for h,_ in boxes]
    checked=lambda h:win32gui.SendMessage(h,win32con.BM_GETCHECK,0,0)
    assert (checked(pin),checked(db))==(0,0)
    assert all(win32gui.IsWindowEnabled(h) for h in (pin,db))
    capture(w,str(Path(filename).with_name('windows-setup-shortcuts.png')))
    if mode in ('none','pin','desktop','both'):
        # Walk every pair on the actual page, then install the chosen pair.
        for h,expected in ((pin,(1,0)),(db,(1,1)),(pin,(0,1)),(db,(0,0))):
            win32gui.SendMessage(h,win32con.BM_CLICK,0,0)
            assert (checked(pin),checked(db))==expected
        if mode in ('pin','both'):win32gui.SendMessage(pin,win32con.BM_CLICK,0,0)
        if mode in ('desktop','both'):win32gui.SendMessage(db,win32con.BM_CLICK,0,0)
        win32gui.PostMessage(win32gui.GetDlgItem(w,1),win32con.BM_CLICK,0,0)
        w,ct=readpage(lambda s:'内置网络核心已启动' in s or 'built-in network core is running' in s)
        assert_plain(w)
        page='\n'.join(label for _,label in ct)
        opted=mode in ('pin','both')
        fail=opted and result=='unconfirmed'
        success=opted and result=='pinned'
        assert (('Windows 未确认首页固定' if cn else 'Windows has not confirmed a Start pin') in page)==fail,page
        assert ('在资源管理器中定位' if cn else 'Show the TailNova shortcut') not in page,page
        assert (('在开始菜单搜索 TailNova' if cn else 'search for TailNova in Start') in page)==fail,page
        assert (('已固定到开始菜单首页' if cn else 'Pinned to Start.') in page)==success,page
        primary=win32gui.GetDlgItem(w,1);secondary=win32gui.GetDlgItem(w,2)
        assert dict(ct)[primary]==('打开' if cn else 'Open')
        assert dict(ct)[secondary]==('关闭' if cn else 'Close') and win32gui.IsWindowEnabled(secondary)
        capture(w,str(Path(filename).with_name('windows-setup-finish.png')))
        if finish=='x':win32gui.PostMessage(w,win32con.WM_CLOSE,0,0)
        else:win32gui.PostMessage(primary if finish=='open' else secondary,win32con.BM_CLICK,0,0)
        assert win32event.WaitForSingleObject(proc,12000)==0,[(win32gui.GetWindowText(x),controls(x)) for x in roots()]
    else:
        win32gui.PostMessage(w,win32con.WM_CLOSE,0,0)
finally:
    if proc and win32event.WaitForSingleObject(proc,3000)!=0:
        win32process.TerminateProcess(proc,0)
        win32event.WaitForSingleObject(proc,3000)
    u.CloseDesktop(desk)
