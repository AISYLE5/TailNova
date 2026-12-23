# Windows of a previously verified TailNova process only. Keep the privileged
# installer out of executable code under the existing installation directory.
if (-not ('TailNovaSetupWindows' -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class TailNovaSetupWindows {
    delegate bool Each(IntPtr h,IntPtr unused);
    [DllImport("user32")] static extern bool EnumWindows(Each each,IntPtr p);
    [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
    [DllImport("user32",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h,StringBuilder text,int size);
    [DllImport("user32",CharSet=CharSet.Unicode)] static extern IntPtr FindWindowEx(IntPtr parent,IntPtr prev,string cls,string title);
    [DllImport("user32")] static extern IntPtr GetWindow(IntPtr h,uint how);
    [DllImport("user32")] static extern bool IsWindowEnabled(IntPtr h);
    [DllImport("user32")] static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
    [DllImport("user32")] static extern IntPtr SendMessageTimeout(IntPtr h,uint m,IntPtr w,IntPtr l,uint flags,uint ms,out UIntPtr result);
    static bool Own(IntPtr h,uint pid) { uint id;return h!=IntPtr.Zero && GetWindowThreadProcessId(h,out id)!=0 && id==pid; }
    static string Class(IntPtr h){var b=new StringBuilder(128);GetClassName(h,b,b.Capacity);return b.ToString();}
    public static bool CloseSettings(uint pid) {
        bool found=false;
        var windows=new List<IntPtr>();
        EnumWindows(delegate(IntPtr h, IntPtr unused){if(Own(h,pid))windows.Add(h);return true;},IntPtr.Zero);
        foreach(var h in windows) {
            if(!Own(h,pid)) continue;
            bool main=Class(h)=="TailNova.UI"; if(main)found=true;
            if(!IsWindowEnabled(h))continue;
            // Cancel the innermost owned native dialog first; don't destroy a
            // disabled owner under its modal message loop. Ignore unrelated forms.
            if(!main && Class(h)=="#32770") {
                var p=GetWindow(h,4);
                for(int i=0;i<24 && Own(p,pid);i++,p=GetWindow(p,4))
                    if(Class(p)=="TailNova.UI"){main=true;break;}
            }
            if(main && Own(h,pid))PostMessage(h,0x10,IntPtr.Zero,IntPtr.Zero);
        }
        return found;
    }
    // Only fall back to the legacy singleton event for its verified window.
    public static int QuitReceiver(uint pid) {
        var p=IntPtr.Zero;
        while((p=FindWindowEx(new IntPtr(-3),p,"TailNova.Receiver",null))!=IntPtr.Zero) {
            if(!Own(p,pid))continue;
            UIntPtr ack;
            var sent=SendMessageTimeout(p,0x805d,IntPtr.Zero,IntPtr.Zero,2,250,out ack);
            return (sent!=IntPtr.Zero && ack.ToUInt64()==1) ? 1 : 2;
        }
        return 0;
    }
}
'@
}
