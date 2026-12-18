// SPDX-License-Identifier: BSD-3-Clause
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;
using System.Windows.Automation;
using static Program;

// Lets files and text be dropped onto the official Tailscale tray icon. The
// icon belongs to Explorer, so this process places an almost transparent OLE
// drop target over it while a mouse drag is in progress. Nothing is sent until
// the user releases the drag over that icon.
internal sealed class TrayDrop : IDisposable
{
    readonly Func<bool> stopped;
    volatile bool stopping;
    readonly System.Windows.Forms.Timer watchdog = new() { Interval = 5000 };
    Thread thread;

    internal TrayDrop(Func<bool> stopped)
    {
        this.stopped = stopped;
        thread = Start();
        watchdog.Tick += (_, _) =>
        {
            if (thread.IsAlive || stopping || stopped()) return;
            thread = Start();
        };
        watchdog.Start();
    }

    Thread Start()
    {
        var worker = new Thread(Run) { IsBackground = true, Name = "TailBridge tray drop" };
        worker.SetApartmentState(ApartmentState.STA);
        worker.Start();
        return worker;
    }

    void Run()
    {
        try
        {
            // Explorer reports UIA rectangles in physical pixels. Give this
            // thread the same coordinates without changing the main UI's DPI.
            if (SetThreadDpiAwarenessContext(new IntPtr(-3) /* PER_MONITOR_AWARE */) == IntPtr.Zero) return;
            Application.SetUnhandledExceptionMode(UnhandledExceptionMode.CatchException, true);
            Application.ThreadException += (_, _) => Application.ExitThread();
            using (var context = new TrayDropContext(() => stopping || stopped()))
                Application.Run(context);
        }
        catch (Exception) { /* The watchdog restarts the listener. */ }
    }

    public void Dispose()
    {
        stopping = true;
        watchdog.Dispose();
        if (thread.IsAlive) thread.Join(2000);
    }

    [DllImport("user32.dll")]
    static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
}

// Mouse polling and OLE callbacks run on the same STA, but a timer tick
// can observe button-up before OLE delivers Drop or DragLeave.
internal sealed class TrayDrag
{
    internal enum Action { None, Locate, Disarm }
    Point start;
    bool pressed, dragging;
    long nextLookup, releaseDeadline;

    internal Action Poll(bool down, Point pt, Size threshold, bool overTarget, long now,
        bool dragStarted = false)
    {
        if (!down)
        {
            if (dragging && overTarget)
            {
                if (releaseDeadline == 0) releaseDeadline = now + 250;
                if (now < releaseDeadline) return Action.None;
            }
            bool disarm = dragging;
            Reset();
            return disarm ? Action.Disarm : Action.None;
        }
        if (releaseDeadline != 0)
        {
            Reset();
            pressed = true;
            start = pt;
            return Action.Disarm;
        }
        if (!pressed) { pressed = true; start = pt; }
        if (dragStarted) dragging = true;
        if (!dragging && Math.Abs(pt.X - start.X) <= threshold.Width &&
            Math.Abs(pt.Y - start.Y) <= threshold.Height) return Action.None;
        // Recheck after a miss or taskbar animation, without moving the
        // target underneath an active OLE hover.
        if (overTarget || now < nextLookup) return Action.None;
        dragging = true;
        nextLookup = now + 250;
        return Action.Locate;
    }

    internal void Located(long now) => nextLookup = now + 500;
    internal void Defer() => nextLookup = 0;

    internal void Reset()
    {
        pressed = dragging = false;
        nextLookup = releaseDeadline = 0;
    }
}

internal sealed class TrayDropContext : ApplicationContext
{
    [DllImport("user32.dll")] static extern short GetAsyncKeyState(int key);
    [DllImport("user32.dll")] static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int index);
    delegate void WinEvent(IntPtr hook, uint id, IntPtr hwnd, int obj, int child, uint thread, uint time);
    [DllImport("user32.dll")] static extern IntPtr SetWinEventHook(uint first, uint last, IntPtr module,
        WinEvent callback, uint process, uint thread, uint flags);
    [DllImport("user32.dll")] static extern bool UnhookWinEvent(IntPtr hook);

    const int VkLButton = 0x01, SmCxDrag = 68, SmCyDrag = 69;

    enum DropKind { None, Files, Text }

    readonly Func<bool> stopping;
    readonly System.Windows.Forms.Timer timer = new() { Interval = 60 };
    readonly WinEvent dragStart;
    readonly IntPtr hook;
    bool dragStarted;
    readonly DropOverlay overlay = new();
    readonly TrayDrag drag = new();
    readonly System.Diagnostics.Stopwatch clock = System.Diagnostics.Stopwatch.StartNew();
    bool overTarget;
    bool locating;
    bool warmed;
    DropKind hoverKind;

    internal TrayDropContext(Func<bool> stopping)
    {
        this.stopping = stopping;
        overlay.DragEnter += (sender, e) =>
        {
            hoverKind = KindOf(e.Data);
            OnDragOver(sender, e);
        };
        overlay.DragOver += OnDragOver;
        overlay.DragLeave += (_, _) => { overTarget = false; overlay.Highlight(false); };
        overlay.DragDrop += OnDragDrop;
        timer.Tick += Tick;
        // Some drag sources never raise EVENT_SYSTEM_DRAGDROPSTART.
        // Keep polling as a fallback. Never query UIA in the native callback.
        dragStart = (_, _, _, _, _, _, _) => { dragStarted = true; timer.Interval = 15; };
        hook = SetWinEventHook(0x000E, 0x000E, IntPtr.Zero, dragStart, 0, 0, 2 /* skip own process */);
        timer.Start();
    }

    void Tick(object? sender, EventArgs e)
    {
        if (stopping()) { timer.Stop(); ExitThread(); return; }
        if (locating) return;
        bool down = (GetAsyncKeyState(VkLButton) & 0x8000) != 0;
        timer.Interval = down ? 20 : hook == IntPtr.Zero ? 30 : 60;
        // Pay UIA startup cost once while idle, never trust this snapshot for a drop.
        if (!warmed)
        {
            warmed = true;
            if (!down)
            {
                DropOverlay.TryFindTailscaleIcon(out _);
                return;
            }
        }
        Point pt = default;
        if (down && !GetCursorPos(out pt)) return;
        var threshold = down ? new Size(Math.Max(GetSystemMetrics(SmCxDrag), 4),
            Math.Max(GetSystemMetrics(SmCyDrag), 4)) : Size.Empty;
        var action = drag.Poll(down, pt, threshold, overTarget, clock.ElapsedMilliseconds,
            dragStarted);
        dragStarted = false;
        switch (action)
        {
            case TrayDrag.Action.Disarm:
                overTarget = false;
                overlay.Disarm();
                break;
            case TrayDrag.Action.Locate:
                if (DropOverlay.NearTray(pt)) Locate();
                else
                {
                    drag.Defer();
                    if (!overlay.IconBounds.IsEmpty) overlay.Disarm();
                }
                break;
        }
    }

    void Locate()
    {
        // UIA may pump messages while Explorer responds. A drop or hover
        // that arrived during the lookup takes precedence over its result.
        locating = true;
        try
        {
            bool found = DropOverlay.TryFindTailscaleIcon(out var icon);
            if (overTarget || stopping() || (GetAsyncKeyState(VkLButton) & 0x8000) == 0) return;
            if (!found)
            {
                overlay.Disarm();
                return;
            }
            drag.Located(clock.ElapsedMilliseconds);
            if (icon == overlay.IconBounds) return;
            overlay.ShowHot(icon);
        }
        finally { locating = false; }
    }

    static DropKind KindOf(IDataObject data)
    {
        try
        {
            if (data.GetDataPresent(DataFormats.FileDrop)) return DropKind.Files;
            if (data.GetDataPresent(DataFormats.UnicodeText) || data.GetDataPresent(DataFormats.Text))
                return DropKind.Text;
        }
        catch (Exception) { }
        return DropKind.None;
    }

    // OLE coordinates are the location of this event, even if the cursor
    // has moved by the time our window processes it.
    static bool Accepts(Rectangle icon, DragEventArgs e) =>
        (e.AllowedEffect & DragDropEffects.Copy) != 0 && icon.Contains(e.X, e.Y);

    void OnDragOver(object? sender, DragEventArgs e)
    {
        overTarget = true;
        var kind = Accepts(overlay.IconBounds, e) ? hoverKind : DropKind.None;
        e.Effect = kind == DropKind.None ? DragDropEffects.None : DragDropEffects.Copy;
        overlay.Highlight(kind != DropKind.None);
    }

    void OnDragDrop(object? sender, DragEventArgs e)
    {
        var icon = overlay.IconBounds;
        drag.Reset();
        overTarget = false;
        overlay.Disarm();
        // The taskbar can move or collapse while the drag is in flight.
        e.Effect = DragDropEffects.None;
        if (!DropOverlay.TryFindTailscaleIcon(out var current) || !SameTarget(icon, current)) return;
        Dispatch(current, e, Deliver);
    }

    internal static bool SameTarget(Rectangle initial, Rectangle current) =>
        !initial.IsEmpty && current == initial;

    internal static void Dispatch(Rectangle icon, DragEventArgs e, Func<DropPayload, bool> deliver)
    {
        e.Effect = DragDropEffects.None;
        if (!Accepts(icon, e)) return;

        // The OLE data object belongs to this callback. Copy its contents now,
        // then perform all file checks, picker startup and transfers off the STA.
        var kind = KindOf(e.Data);
        if (kind == DropKind.None) return;
        DropPayload payload;
        try
        {
            if (kind == DropKind.Files)
            {
                var paths = e.Data.GetData(DataFormats.FileDrop) switch
                {
                    string[] many => many,
                    string one => new[] { one },
                    object[] entries => entries.Cast<string>().ToArray(),
                    _ => throw new InvalidDataException()
                };
                payload = DropPayload.FromFiles(paths);
            }
            else
            {
                string? text = e.Data.GetData(DataFormats.UnicodeText) as string;
                if (string.IsNullOrEmpty(text)) text = e.Data.GetData(DataFormats.Text) as string;
                payload = DropPayload.FromText(text ?? "");
            }
        }
        catch (Exception)
        {
            _ = Task.Run(() => ShowMessage(kind == DropKind.Files ? InvalidFiles : InvalidText, true));
            return;
        }
        e.Effect = DragDropEffects.Copy;
        _ = Task.Run(() => deliver(payload));
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            if (hook != IntPtr.Zero) UnhookWinEvent(hook);
            timer.Dispose();
            overlay.Dispose();
        }
        base.Dispose(disposing);
    }
}

abstract class TraySurface : Form
{
    [StructLayout(LayoutKind.Sequential)]
    struct MinMaxInfo
    {
        public Point Reserved, MaxSize, MaxPosition, MinTrackSize, MaxTrackSize;
    }

    protected TraySurface()
    {
        FormBorderStyle = FormBorderStyle.None;
        ShowInTaskbar = false;
        TopMost = true;
        StartPosition = FormStartPosition.Manual;
        AutoScaleMode = AutoScaleMode.None;

        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint |
                 ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
    }

    protected override bool ShowWithoutActivation => true;

    protected override CreateParams CreateParams
    {
        get
        {
            var cp = base.CreateParams;
            cp.ExStyle |= 0x00000008 /* WS_EX_TOPMOST */ | 0x00000080 /* WS_EX_TOOLWINDOW */ |
                          0x08000000 /* WS_EX_NOACTIVATE */;
            return cp;
        }
    }

    // Borderless forms are still clamped to the system minimum tracking size.
    protected override void WndProc(ref Message m)
    {
        if (m.Msg == 0x0024 /* WM_GETMINMAXINFO */)
        {
            var mmi = Marshal.PtrToStructure<MinMaxInfo>(m.LParam);
            mmi.MinTrackSize = new Point(1, 1);
            Marshal.StructureToPtr(mmi, m.LParam, false);
            return;
        }
        base.WndProc(ref m);
    }
}

// A separate, mouse-transparent label keeps the full OLE target active,
// including the margins around the rounded corners.
sealed class SendBadge : TraySurface
{
    readonly string label = T("发送", "Send");

    internal SendBadge()
    {
        BackColor = Color.FromArgb(225, 239, 255);
        Opacity = 0.99; // Layered windows with WS_EX_TRANSPARENT pass pointer events through.
    }

    protected override CreateParams CreateParams
    {
        get
        {
            var cp = base.CreateParams;
            cp.ExStyle |= 0x20; // WS_EX_TRANSPARENT
            return cp;
        }
    }

    internal static Rectangle BadgeBounds(Rectangle icon)
    {
        int side = Math.Min(icon.Width, icon.Height);
        int width = Math.Max(1, side - 2 * (side / 24));
        int height = Math.Max(1, (int)Math.Round(width * 0.86));
        return new Rectangle(icon.X + (icon.Width - width) / 2,
            icon.Y + (icon.Height - height) / 2, width, height);
    }

    static GraphicsPath Outline(int w, int h, float inset)
    {
        float d = h * 0.44f;
        var path = new GraphicsPath();
        path.AddArc(inset, inset, d, d, 180, 90);
        path.AddArc(w - d - inset, inset, d, d, 270, 90);
        path.AddArc(w - d - inset, h - d - inset, d, d, 0, 90);
        path.AddArc(inset, h - d - inset, d, d, 90, 90);
        path.CloseFigure();
        return path;
    }

    internal void Display(Rectangle icon, Form owner)
    {
        Bounds = BadgeBounds(icon);
        using var path = Outline(Width, Height, 0);
        Region = new Region(path);
        Show(owner);
    }

    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        g.SmoothingMode = SmoothingMode.AntiAlias;
        using var pen = new Pen(Color.FromArgb(68, 139, 222), Math.Max(1, Width / 30f));
        using var path = Outline(Width, Height, pen.Width / 2);
        g.DrawPath(pen, path);
        float pixels = Math.Max(1, (float)Math.Round(Width * (Chinese ? 0.36 : 0.30)));
        using var font = new Font("Microsoft YaHei UI", pixels, FontStyle.Regular, GraphicsUnit.Pixel);
        g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
        using var ink = new SolidBrush(Color.FromArgb(12, 71, 149));
        using var format = new StringFormat(StringFormatFlags.NoWrap)
        {
            Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center
        };
        g.DrawString(label, font, ink, ClientRectangle, format);
    }
}

sealed class DropOverlay : TraySurface
{
    readonly SendBadge badge = new();
    internal Rectangle IconBounds { get; private set; }

    internal DropOverlay()
    {
        AllowDrop = true;
        Opacity = 0.01;
    }

    internal void ShowHot(Rectangle icon)
    {
        IconBounds = icon;
        Bounds = icon;
        Region = new Region(new Rectangle(Point.Empty, icon.Size));
        Show();
    }

    internal void Highlight(bool active)
    {
        if (!Visible || badge.Visible == active) return;
        if (active) badge.Display(IconBounds, this);
        else badge.Hide();
    }

    internal void Disarm()
    {
        IconBounds = Rectangle.Empty;
        if (badge.Visible) badge.Hide();
        if (Visible) Hide();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing) badge.Dispose();
        base.Dispose(disposing);
    }

    internal static bool MatchesName(string name) =>
        System.Text.RegularExpressions.Regex.IsMatch(name.Trim(),
            @"\ATailscale(?:$|[:：,，\r\n]|\s+[-–—(（])",
            System.Text.RegularExpressions.RegexOptions.IgnoreCase |
            System.Text.RegularExpressions.RegexOptions.CultureInvariant);

    static readonly string[] TrayClasses = ["Shell_TrayWnd", "TopLevelWindowForOverflowXamlIsland"];
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    static extern IntPtr FindWindow(string cls, string? name);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr window, out BoundsRect bounds);
    [StructLayout(LayoutKind.Sequential)]
    struct BoundsRect { public int Left, Top, Right, Bottom; }

    internal static bool NearTray(Point pt)
    {
        foreach (var cls in TrayClasses)
        {
            var hwnd = FindWindow(cls, null);
            if (hwnd == IntPtr.Zero || !IsWindowVisible(hwnd)) continue;
            if (!GetWindowRect(hwnd, out var r)) return true;
            var area = Rectangle.FromLTRB(r.Left, r.Top, r.Right, r.Bottom);
            area.Inflate(384, 384);
            if (area.Contains(pt)) return true;
        }
        return false;
    }

    // Fetch each tray's properties in one UIA request. Discard the snapshot
    // after this query so release always validates a fresh set of bounds.
    internal static bool TryFindTailscaleIcon(out Rectangle icon)
    {
        icon = Rectangle.Empty;
        try
        {
            var cache = new CacheRequest { AutomationElementMode = AutomationElementMode.None };
            cache.Add(AutomationElement.NameProperty);
            cache.Add(AutomationElement.BoundingRectangleProperty);
            cache.Add(AutomationElement.IsOffscreenProperty);
            foreach (string cls in TrayClasses)
            {
                var hwnd = FindWindow(cls, null);
                if (hwnd == IntPtr.Zero || !IsWindowVisible(hwnd)) continue;
                var win = AutomationElement.FromHandle(hwnd);
                if (win.Current.IsOffscreen) continue;
                using var active = cache.Activate();
                var items = win.FindAll(TreeScope.Descendants,
                    new PropertyCondition(AutomationElement.AutomationIdProperty, "NotifyItemIcon"));
                // Windows 11 sometimes reports an inflated bounding rectangle
                // for one item (observed 659 px wide for a 72 px high icon).
                // Neighbouring tray items give the real slot size, so clamp.
                int slotWidth = 0;
                foreach (AutomationElement other in items)
                {
                    try
                    {
                        var o = other.Cached.BoundingRectangle;
                        if (o.IsEmpty || double.IsInfinity(o.Width) || o.Width < 1 || o.Height < 1) continue;
                        if (o.Width <= o.Height * 1.1 && o.Width > slotWidth) slotWidth = (int)o.Width;
                    }
                    catch (Exception) { }
                }
                foreach (AutomationElement item in items)
                {
                    string name;
                    try { name = item.Cached.Name ?? ""; } catch (Exception) { continue; }
                    if (!MatchesName(name) || item.Cached.IsOffscreen) continue;
                    var r = item.Cached.BoundingRectangle;
                    if (r.IsEmpty || r.Width < 1 || r.Height < 1 || double.IsInfinity(r.Width)) continue;
                    int width = (int)r.Width;
                    if (slotWidth == 0 && width > r.Height * 1.5) continue;
                    if (slotWidth > 0) width = Math.Min(width, slotWidth);
                    if (!icon.IsEmpty) return false; // Ambiguous target.
                    icon = Rectangle.FromLTRB((int)r.Left, (int)r.Top, (int)r.Left + width, (int)r.Bottom);
                }
            }
            return !icon.IsEmpty;
        }
        catch (Exception) { return false; }
    }
}
