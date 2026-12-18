// SPDX-License-Identifier: BSD-3-Clause
using Microsoft.Win32;
using System.Runtime.InteropServices;
using static Program;
using UI = DesktopUi;

// A message-only window receives just the registered combination. Store it
// in WM_HOTKEY format (virtual key in the high word, modifiers in the low).
internal sealed class SendShortcut : NativeWindow, IDisposable
{
    const string WindowName = "TailBridge.Clipboard2.Shortcut";
    const int Reload = 0x8001, HotKey = 0x0312, NoRepeat = 0x4000;
    internal const int Default = ((int)Keys.C << 16) | 6;
    static readonly IntPtr MessageOnly = new(-3);
    [DllImport("user32.dll")] static extern bool RegisterHotKey(IntPtr window, int id, int modifiers, int key);
    [DllImport("user32.dll")] static extern bool UnregisterHotKey(IntPtr window, int id);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string? cls, string caption);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeout(IntPtr window, int msg,
        IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] static extern int GetMessageTime();

    readonly Func<bool> available;
    int current, id;

    internal SendShortcut(Func<bool> available, string caption = WindowName)
    {
        this.available = available;
        CreateHandle(new CreateParams { Parent = MessageOnly, Caption = caption });
    }

    internal static bool Valid(int code)
    {
        int key = code >> 16;
        return code == 0 || ((code & 0xffff) is 1 or 2 or 3 or 5 or 6 or 7 &&
            key is >= 65 and <= 90 or >= 48 and <= 57 or >= 112 and <= 122);
    }

    internal static int Read()
    {
        try
        {
            using var settings = Registry.CurrentUser.OpenSubKey(Data);
            var value = settings?.GetValue("sendHotKey");
            return value == null ? Default : value is int code && Valid(code) ? code : 0;
        }
        catch { return 0; }
    }

    // Acquire the replacement first so a conflict preserves the old binding.
    internal bool Apply(int code)
    {
        if (!Valid(code)) return false;
        if (current == code) return true;
        int next = id == 1 ? 2 : 1;
        if (code != 0 && !RegisterHotKey(Handle, next, (code & 7) | NoRepeat, code >> 16)) return false;
        if (current != 0) UnregisterHotKey(Handle, id);
        current = code;
        id = next;
        return true;
    }

    internal enum Result { Offline, Busy, Conflict, Applied }

    internal static Result RefreshBinding()
    {
        var window = FindWindowEx(MessageOnly, IntPtr.Zero, null, WindowName);
        if (window == IntPtr.Zero) return Result.Offline;
        if (SendMessageTimeout(window, Reload, IntPtr.Zero, IntPtr.Zero, 2, 500, out var reply) == IntPtr.Zero)
            return Result.Busy;
        return reply == IntPtr.Zero ? Result.Conflict : Result.Applied;
    }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg == Reload)
        {
            m.Result = Apply(Read()) ? new IntPtr(1) : IntPtr.Zero;
            return;
        }
        if (m.Msg != HotKey) { base.WndProc(ref m); return; }
        if (current == 0 || m.WParam.ToInt64() != id || m.LParam.ToInt64() != current ||
            unchecked((uint)(Environment.TickCount - GetMessageTime())) > 1000 || !available()) return;
        if (!ShortcutField.RouteToEditor(current)) _ = ClipboardSender.Send();
    }

    public void Dispose()
    {
        Apply(0);
        DestroyHandle();
    }
}

internal sealed class ShortcutField : TextBox
{
    // Windows sends the currently registered combination to the receiver
    // instead of the focused textbox. Route it back only while editing.
    const string Editor = "TailBridge.Clipboard2.ShortcutField";
    const int Recorded = 0x8002;
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern bool SetProp(IntPtr window, string name, IntPtr value);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr GetProp(IntPtr window, string name);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr RemoveProp(IntPtr window, string name);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr window, int message, IntPtr w, IntPtr l);
    IntPtr owner;
    internal int Code { get; private set; }
    internal event Action? Changed, Cancelled, Confirmed, InvalidKey;

    internal ShortcutField()
    {
        ReadOnly = true;
        ShortcutsEnabled = false;
        BackColor = SystemColors.Window;
        TextAlign = HorizontalAlignment.Center;
        ImeMode = ImeMode.Disable;
        AccessibleName = T("按下快捷键组合", "Press a shortcut");
    }

    internal static bool RouteToEditor(int code)
    {
        var form = GetForegroundWindow();
        if (form == IntPtr.Zero) return false;
        var editor = GetProp(form, Editor);
        if (editor == IntPtr.Zero) return false;
        PostMessage(editor, Recorded, new IntPtr(code), IntPtr.Zero);
        return true;
    }

    protected override void OnGotFocus(EventArgs e)
    {
        base.OnGotFocus(e);
        owner = FindForm()?.Handle ?? IntPtr.Zero;
        if (owner != IntPtr.Zero) SetProp(owner, Editor, Handle);
        SelectAll();
    }

    void Detach()
    {
        if (owner != IntPtr.Zero) RemoveProp(owner, Editor);
        owner = IntPtr.Zero;
    }

    protected override void OnLostFocus(EventArgs e) { Detach(); base.OnLostFocus(e); }
    protected override void OnHandleDestroyed(EventArgs e) { Detach(); base.OnHandleDestroyed(e); }

    protected override void WndProc(ref Message m)
    {
        if (m.Msg != Recorded) { base.WndProc(ref m); return; }
        int code = unchecked((int)m.WParam.ToInt64());
        if (Focused && code != 0 && SendShortcut.Valid(code)) Record(code);
    }

    internal void Display(int code)
    {
        Code = code;
        int vk = code >> 16;
        Text = code == 0 ? T("已停用", "Disabled") :
            ((code & 2) != 0 ? "Ctrl + " : "") + ((code & 1) != 0 ? "Alt + " : "") +
            ((code & 4) != 0 ? "Shift + " : "") + (vk >= 112 ? "F" + (vk - 111) : ((char)vk).ToString());
    }

    void Record(int code)
    {
        Display(code);
        SelectAll();
        Changed?.Invoke();
    }

    protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
    {
        if (keyData is Keys.Tab or (Keys.Shift | Keys.Tab) or (Keys.Alt | Keys.F4))
            return base.ProcessCmdKey(ref msg, keyData);
        if (keyData == Keys.Escape) { Cancelled?.Invoke(); return true; }
        if (keyData == Keys.Enter) { Confirmed?.Invoke(); return true; }
        int vk = (int)(keyData & Keys.KeyCode);
        if (vk is 16 or 17 or 18) return true;
        int code = (vk << 16) | ((keyData & Keys.Control) != 0 ? 2 : 0) |
            ((keyData & Keys.Alt) != 0 ? 1 : 0) | ((keyData & Keys.Shift) != 0 ? 4 : 0);
        if (code != 0 && SendShortcut.Valid(code)) Record(code);
        else InvalidKey?.Invoke();
        return true;
    }
}

internal sealed class ShortcutOptions : Panel
{
    readonly ShortcutField field = new() { BorderStyle = BorderStyle.None, BackColor = Color.White };
    readonly Label hint = UI.Label("", 0, 86, 448, 44);

    internal ShortcutOptions()
    {
        UI.Heading(this, T("全局快捷键", "Global shortcut"), "\uE765", 0, 0);
        var input = UI.Frame(field, 0, 40, 348);
        input.Cursor = Cursors.IBeam;
        hint.TextAlign = ContentAlignment.TopLeft;
        var save = UI.Action(T("保存", "Save"), 360, 41, 88, primary: true);
        var off = UI.Action(T("停用", "Disable"), 264, 0, 80, plain: true);
        var reset = UI.Action(T("恢复默认", "Reset"), 352, 0, 96, plain: true);
        off.Height = reset.Height = UI.Px(28);
        field.Enter += (_, _) => hint.Text = T("请直接按组合键，Enter 保存，Esc 取消。",
            "Press a combination. Enter saves, Esc cancels.");
        field.Changed += () => hint.Text = T("按 Enter 或点击“保存”应用新快捷键，Esc 取消。",
            "Press Enter or click Save to apply. Esc cancels.");
        field.InvalidKey += () => hint.Text = T("请按住 Ctrl 或 Alt，可加 Shift，再按字母、数字或 F1–F11。",
            "Hold Ctrl or Alt, optionally Shift, then a letter, digit or F1–F11.");
        field.Confirmed += () => save.PerformClick();
        field.Cancelled += () => { LoadSetting(); save.Focus(); };
        save.Click += (_, _) => { save.Focus(); Store(field.Code); };
        off.Click += (_, _) => Store(0);
        reset.Click += (_, _) => Store(SendShortcut.Default);
        Controls.AddRange([input, save, off, reset, hint]);
        LoadSetting();
    }

    internal void LoadSetting()
    {
        int code = SendShortcut.Read();
        field.Display(code);
        Describe(SendShortcut.RefreshBinding(), code);
    }

    void Store(int code)
    {
        try
        {
            int previous = SendShortcut.Read();
            using var settings = Registry.CurrentUser.CreateSubKey(Data);
            settings.SetValue("sendHotKey", code, RegistryValueKind.DWord);
            var result = SendShortcut.RefreshBinding();
            if (result is SendShortcut.Result.Conflict or SendShortcut.Result.Busy)
            {
                settings.SetValue("sendHotKey", previous, RegistryValueKind.DWord);
                SendShortcut.RefreshBinding();
                code = previous;
            }
            field.Display(code);
            Describe(result, code);
        }
        catch { hint.Text = T("无法保存快捷键。", "Could not save the shortcut."); }
    }

    void Describe(SendShortcut.Result result, int code) => hint.Text = result switch
    {
        SendShortcut.Result.Conflict => T("快捷键被占用，请换一个组合。", "Shortcut unavailable. Choose another combination."),
        SendShortcut.Result.Busy => T("接收器忙，请稍后重试。", "Receiver busy. Try again later."),
        SendShortcut.Result.Offline => T("后台接收器启动后生效。", "Takes effect when the receiver starts."),
        _ => code == 0 ? T("已停用快捷键。", "Shortcut disabled.") :
            T("按此组合键发送剪贴板内容。点击输入框可修改。", "Sends clipboard contents. Click the field to change the shortcut.")
    };
}
