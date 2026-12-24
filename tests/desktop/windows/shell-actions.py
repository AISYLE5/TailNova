"""Private-desktop smoke for the real post-setup binary. Never pins or starts a receiver."""
import ctypes
import ctypes.wintypes as w
from pathlib import Path
import subprocess,sys,time,uuid
from support import DEDICATED, require_dedicated
require_dedicated()
import win32api,win32con as wc,win32gui as gui,win32process as wp,win32event
u=ctypes.WinDLL("user32",use_last_error=True)

def run_child(exe):
    # Only regular desktop tokens are eligible for a post-setup GUI.
    assert not ctypes.windll.shell32.IsUserAnAdmin()
    cls=gui.WNDCLASS();cls.hInstance=win32api.GetModuleHandle(None)
    cls.lpszClassName="TailNova.UI";cls.lpfnWndProc=gui.DefWindowProc
    gui.RegisterClass(cls)
    # Mock an already-running main window so the production Open action restores
    # it rather than starting a data receiver. No clipboard or accounts are used.
    app=gui.CreateWindow(cls.lpszClassName,"TailNova smoke test",wc.WS_OVERLAPPEDWINDOW,0,0,150,100,0,0,cls.hInstance,None)
    def pump_until(test,seconds=12):
        stop=time.monotonic()+seconds
        while time.monotonic()<stop:
            gui.PumpWaitingMessages()
            if test():return
            time.sleep(.025)
        raise RuntimeError("timed out on private desktop")
    try:
        assert gui.FindWindow("TailNova.UI",None)==app and not gui.IsWindowVisible(app)
        with subprocess.Popen([exe,"--desktop-open"]) as p:
            pump_until(lambda:p.poll() is not None)
            assert p.returncode==0 and gui.IsWindowVisible(app)
        print("PASS: the real desktop Open action activated the existing TailNova window")
        # A malformed return token must fail *without prompting or attempting
        # to pin*. Never exercise a writable pin request on the developer account.
        with subprocess.Popen([exe,"--desktop-pin","invalid-test-token"]) as p:
            try:pump_until(lambda:p.poll() is not None)
            finally:
                if p.poll() is None:p.terminate()
            assert p.returncode!=0
        print("PASS: failed setup request exited without a dialog")
    finally:
        gui.DestroyWindow(app);gui.UnregisterClass(cls.lpszClassName,cls.hInstance)

def main():
    exe=Path(sys.argv[1]).resolve()
    assert exe.name=="TailNova.exe"
    if len(sys.argv)>2:
        assert sys.argv[2]=="--private";run_child(exe);return
    name="TailNovaShellTest"+uuid.uuid4().hex
    u.CreateDesktopW.argtypes=[w.LPCWSTR,w.LPCWSTR,w.LPVOID,w.DWORD,w.DWORD,w.LPVOID];u.CreateDesktopW.restype=w.HANDLE
    u.CloseDesktop.argtypes=[w.HANDLE]
    desk=u.CreateDesktopW(name,None,None,0,0x1ff,None)
    assert desk
    si=wp.STARTUPINFO();si.lpDesktop=name
    proc=thread=None
    try:
        args=[sys.executable,str(Path(__file__).resolve()),DEDICATED,str(exe),"--private"]
        proc,thread,_,_=wp.CreateProcess(sys.executable,subprocess.list2cmdline(args),None,None,False,0,None,None,si)
        if win32event.WaitForSingleObject(proc,35000)!=0:
            wp.TerminateProcess(proc,1);raise RuntimeError("private-desktop test timed out")
        assert wp.GetExitCodeProcess(proc)==0
        print("PASS: native post-setup actions on an isolated desktop")
    finally:
        if thread:thread.Close()
        if proc:
            if win32event.WaitForSingleObject(proc,0)!=0:
                wp.TerminateProcess(proc,1)
                win32event.WaitForSingleObject(proc,5000)
            proc.Close()
        u.CloseDesktop(desk)

if __name__=="__main__":main()
