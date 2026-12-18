// SPDX-License-Identifier: BSD-3-Clause
using System.Drawing.Drawing2D;
using System.Runtime.InteropServices;
using static Program;

// Settings put the destination and shortcut first, with installation actions
// secondary (§2.8). Shared 4/8/16/24 spacing and 13/16/24 type (§3.6, §4.1).
internal static class DesktopUi
{
    [DllImport("user32.dll")] static extern bool SetProcessDPIAware();
    static float scale = 1;
    internal static void Initialize()
    {
        SetProcessDPIAware();
        using var screen = Graphics.FromHwnd(IntPtr.Zero);
        scale = screen.DpiX / 96f;
    }

    internal static int Px(int value) => (int)Math.Round(value * scale);
    internal static Rectangle Box(int x, int y, int width, int height) =>
        new(Px(x), Px(y), Px(width), Px(height));

    internal static readonly Color Ink = Color.FromArgb(24, 37, 55);
    internal static readonly Color Muted = Color.FromArgb(82, 99, 120);
    internal static readonly Color Accent = Color.FromArgb(12, 88, 177);
    internal static readonly Color Tint = Color.FromArgb(234, 244, 255);
    static readonly Color Line = Color.FromArgb(221, 229, 239);
    static readonly Color Border = Color.FromArgb(171, 187, 206);
    internal static readonly Color Surface = Color.FromArgb(245, 248, 252);
    static Font Face(int size, bool bold = false) => new(Chinese ? "Microsoft YaHei UI" : "Segoe UI",
        Px(size), bold ? FontStyle.Bold : FontStyle.Regular, GraphicsUnit.Pixel);

    // Initialized after the UI process has picked its DPI context.
    static class Fonts
    {
        internal static readonly Font Body = Face(14), Small = Face(13), Heading = Face(16, true),
            Title = Face(24, true), Wordmark = new("Segoe UI", Px(24), FontStyle.Bold, GraphicsUnit.Pixel),
            Symbol = new("Segoe MDL2 Assets", Px(18), GraphicsUnit.Pixel);
    }
    internal static Font Symbol => Fonts.Symbol;
    internal static Font Title => Fonts.Title;

    internal static Form Window(string caption, int width, int height) => new()
    {
        Text = caption, AutoScaleMode = AutoScaleMode.None, Font = Fonts.Body, ShowIcon = false,
        ClientSize = new Size(Px(width), Px(height)), BackColor = Color.White, ForeColor = Ink,
        StartPosition = FormStartPosition.CenterScreen, FormBorderStyle = FormBorderStyle.FixedDialog,
        MaximizeBox = false, MinimizeBox = false
    };

    internal static Label Label(string text, int x, int y, int w, int h, bool heading = false) => new()
    {
        Text = text, UseMnemonic = false, Bounds = Box(x, y, w, h), Font = heading ? Fonts.Heading : Fonts.Small,
        ForeColor = heading ? Ink : Muted, TextAlign = ContentAlignment.MiddleLeft, AutoEllipsis = true
    };

    internal static Label Rule(int x, int y, int width) => new()
    {
        Bounds = new Rectangle(Px(x), Px(y), Px(width), 1), BackColor = Line
    };

    internal static void Heading(Control parent, string title, string glyph, int x, int y)
    {
        var symbol = Label(glyph, x, y, 28, 28);
        symbol.AutoEllipsis = false;
        symbol.Font = Fonts.Symbol;
        symbol.ForeColor = Accent;
        parent.Controls.AddRange([symbol, Label(title, x + 30, y, 240, 28, true)]);
    }

    static GraphicsPath Rounded(Rectangle bounds, int radius)
    {
        var path = new GraphicsPath();
        int d = 2 * Px(radius);
        path.AddArc(bounds.X, bounds.Y, d, d, 180, 90);
        path.AddArc(bounds.Right - d, bounds.Y, d, d, 270, 90);
        path.AddArc(bounds.Right - d, bounds.Bottom - d, d, d, 0, 90);
        path.AddArc(bounds.X, bounds.Bottom - d, d, d, 90, 90);
        path.CloseFigure();
        return path;
    }

    internal static void Brand(Form form)
    {
        var mark = new Panel { Bounds = Box(28, 24, 48, 48) };
        mark.Paint += (_, e) =>
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using var shape = Rounded(new Rectangle(0, 0, mark.Width - 1, mark.Height - 1), 12);
            using var fill = new LinearGradientBrush(mark.ClientRectangle, Color.FromArgb(39, 134, 236), Accent, 55f);
            g.FillPath(fill, shape);
            using var stroke = new Pen(Color.White, Px(3)) { StartCap = LineCap.Round, EndCap = LineCap.Round, LineJoin = LineJoin.Round };
            g.DrawLines(stroke, new Point[] { new(Px(11), Px(18)), new(Px(35), Px(18)), new(Px(29), Px(12)) });
            g.DrawLines(stroke, new Point[] { new(Px(36), Px(30)), new(Px(12), Px(30)), new(Px(18), Px(36)) });
        };
        var title = Label("TailBridge", 88, 18, 196, 34, true);
        title.Font = Fonts.Wordmark;
        form.Controls.AddRange([mark, title, Rule(0, 96, 504)]);
    }

    internal static Button Action(string text, int x, int y, int w, bool primary = false, bool plain = false) =>
        new UiButton(primary, plain) { Text = text, Bounds = Box(x, y, w, 38), Font = Fonts.Body,
            FlatStyle = FlatStyle.Flat, Cursor = Cursors.Hand, UseMnemonic = false };

    sealed class UiButton(bool primary, bool plain) : Button
    {
        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            bool hover = Enabled && ClientRectangle.Contains(PointToClient(Cursor.Position));
            var color = !Enabled ? Surface : primary ? (hover ? Color.FromArgb(12, 71, 149) : Accent) :
                hover ? Tint : BackColor;
            var text = !Enabled ? Muted : primary ? Color.White : plain ? Accent : Ink;
            var rect = new Rectangle(0, 0, Width - 1, Height - 1);
            using var shape = Rounded(rect, 7);
            using var fill = new SolidBrush(color);
            g.FillPath(fill, shape);
            if (!plain && !primary)
            {
                using var line = new Pen(hover ? Accent : Border);
                g.DrawPath(line, shape);
            }
            TextRenderer.DrawText(g, Text, Font, rect, text, TextFormatFlags.HorizontalCenter |
                TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
            if (Focused && ShowFocusCues)
                ControlPaint.DrawFocusRectangle(g, Rectangle.Inflate(rect, -Px(4), -Px(4)), text, color);
        }
    }

    internal static Panel Frame(Control input, int x, int y, int w)
    {
        var frame = new Panel { Bounds = Box(x, y, w, 40), BackColor = Color.White };
        input.Font = Fonts.Body;
        input.ForeColor = Ink;
        input.Width = Px(w - 20);
        input.Left = Px(10);
        frame.Controls.Add(input);
        frame.Click += (_, _) => input.Focus();
        input.Top = (frame.Height - input.Height) / 2;
        input.GotFocus += (_, _) => frame.Invalidate();
        input.LostFocus += (_, _) => frame.Invalidate();
        frame.Paint += (_, e) =>
        {
            e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;
            using var path = Rounded(new Rectangle(1, 1, frame.Width - 3, frame.Height - 3), 7);
            using var pen = new Pen(input.Focused ? Accent : Border, input.Focused ? Px(2) : 1);
            e.Graphics.DrawPath(pen, path);
        };
        return frame;
    }

    internal static ComboBox DeviceSelector()
    {
        var combo = new ComboBox
        {
            Font = Fonts.Body, Bounds = Box(28, 157, 348, 38), DropDownStyle = ComboBoxStyle.DropDownList,
            DrawMode = DrawMode.OwnerDrawFixed, ItemHeight = Px(38) - 6,
            IntegralHeight = false, DropDownHeight = Px(224), DropDownWidth = Px(448),
            AccessibleName = T("默认发送设备", "Default device")
        };
        combo.DrawItem += (_, e) =>
        {
            if (e.Index < 0 || e.Index >= combo.Items.Count) return;
            bool highlighted = (e.State & DrawItemState.Selected) != 0 && (e.State & DrawItemState.ComboBoxEdit) == 0;
            using var fill = new SolidBrush(highlighted ? Tint : Color.White);
            e.Graphics.FillRectangle(fill, e.Bounds);
            TextRenderer.DrawText(e.Graphics, combo.GetItemText(combo.Items[e.Index]), combo.Font,
                Rectangle.Inflate(e.Bounds, -Px(8), 0), highlighted ? Accent : Ink, TextFormatFlags.VerticalCenter |
                TextFormatFlags.EndEllipsis | TextFormatFlags.SingleLine | TextFormatFlags.NoPrefix);
        };
        return combo;
    }

    internal static ListBox DeviceList()
    {
        var list = new ListBox
        {
            Bounds = Box(20, 104, 432, 248), BorderStyle = BorderStyle.None, IntegralHeight = false,
            DrawMode = DrawMode.OwnerDrawFixed, ItemHeight = Px(62),
            AccessibleName = T("在线手机", "Online phones")
        };
        list.DrawItem += (_, e) =>
        {
            if (e.Index < 0 || e.Index >= list.Items.Count || list.Items[e.Index] is not Node peer) return;
            bool selected = (e.State & DrawItemState.Selected) != 0;
            var g = e.Graphics;
            var r = e.Bounds;
            g.FillRectangle(Brushes.White, r);
            g.SmoothingMode = SmoothingMode.AntiAlias;
            using var shape = Rounded(Rectangle.Inflate(r, -1, -Px(2)), 8);
            using var fill = new SolidBrush(selected ? Tint : Surface);
            g.FillPath(fill, shape);
            void Draw(string text, Font font, Color color, int x, int y, int width, int height)
            {
                var area = new Rectangle(r.X + Px(x), r.Y + Px(y), width, Px(height));
                TextRenderer.DrawText(g, text, font, area, color, TextFormatFlags.SingleLine |
                    TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
            }
            Draw("\uE8EA", Symbol, Accent, 16, 0, Px(28), 62);
            Draw(peer.HostName ?? "Android", Fonts.Heading, Ink, 52, 7, r.Width - Px(104), 26);
            Draw(peer.Ip, Fonts.Small, Muted, 52, 32, r.Width - Px(104), 22);
            if (selected) Draw("\uE73E", Symbol, Accent, (int)(r.Width / scale) - 40, 0, Px(28), 62);
            if ((e.State & DrawItemState.Focus) != 0)
                ControlPaint.DrawFocusRectangle(g, Rectangle.Inflate(r, -Px(4), -Px(4)));
        };
        return list;
    }
}
