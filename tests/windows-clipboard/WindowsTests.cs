// SPDX-License-Identifier: BSD-3-Clause
using System.Diagnostics;
using System.IO.Compression;
using System.Reflection;
using System.Runtime.InteropServices;

// No installation, clipboard access, live peers or file transfers.
internal static class WindowsTests
{
    static string MaxText => "中文😺\r\n" + new string('x', Wire.Limit - 12);

    static void Check(bool ok, string description)
    {
        if (!ok) throw new Exception(description);
    }

    static void Reject(Action action)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new Exception("Invalid payload accepted");
    }

    static DropPayload RoundTrip(DropPayload payload)
    {
        using var stream = new MemoryStream();
        payload.WriteTo(stream);
        stream.Position = 0;
        return DropPayload.ReadFrom(stream);
    }

    static void Payloads()
    {
        Reject(() => DropPayload.FromText(MaxText + "x"));
        Reject(() => DropPayload.FromText(""));
        Reject(() => DropPayload.FromText("x\0y"));
        var files = DropPayload.FromFiles(["one two.txt", "中文.txt"]);
        Check(RoundTrip(files).Files!.SequenceEqual(files.Files!), "Multiple paths");
        var many = Enumerable.Range(0, 3000).Select(i =>
            Path.GetFullPath("中文 folder " + new string('x', 90) + i + ".txt")).ToArray();
        var batches = Program.Batches(RoundTrip(DropPayload.FromFiles(many)).Files!).ToArray();
        Check(batches.Length > 1 && batches.SelectMany(b => b).SequenceEqual(many), "Lossless ordered batches");
        Check(batches.All(b => b.Length > 0 && b.Sum(path => path.Length + 3) <= 30000), "Quoted command budget");
        Reject(() => DropPayload.FromFiles([]));
        Reject(() => DropPayload.ReadFrom(new MemoryStream(BitConverter.GetBytes(int.MaxValue))));
        Reject(() => DropPayload.ReadFrom(new MemoryStream([4, 0, 0, 0, (byte)'T', 0, 65])));
        Reject(() => DropPayload.ReadFrom(new MemoryStream([3, 0, 0, 0, (byte)'?', 0, 65])));
    }

    static void ClipboardFormats()
    {
        var data = new DataObject();
        data.SetText("原文本");
        var text = ClipboardSender.Capture(data);
        data.SetText("replacement");
        Check(text().Text == "原文本", "Capture text before clipboard changes");

        using var bitmap = new Bitmap(7, 5);
        bitmap.SetPixel(2, 3, Color.FromArgb(120, 10, 80, 100));
        data.SetImage(bitmap);
        var capture = ClipboardSender.Capture(data);
        bitmap.SetPixel(2, 3, Color.Red);
        var image = RoundTrip(capture());
        Check(image.Png != null && image.Text == null && image.Files == null, "Bitmap before text");
        using var png = new MemoryStream(image.Png!);
        using var decoded = new Bitmap(png);
        Check(decoded.Size == bitmap.Size && decoded.GetPixel(2, 3).ToArgb() ==
            Color.FromArgb(120, 10, 80, 100).ToArgb(), "Bitmap snapshot preserves alpha and pixels");
        data.SetData("PNG", false, png);
        var fromPng = ClipboardSender.Capture(data)();
        using var pngStream = new MemoryStream(fromPng.Png!);
        using var copy = new Bitmap(pngStream);
        Check(copy.GetPixel(2, 3) == decoded.GetPixel(2, 3), "Prefer native PNG over bitmap");
        string[] files = [Path.GetFullPath("中文 1.jpg"), Path.GetFullPath("two.pdf")];
        data.SetData(DataFormats.FileDrop, files);
        var fileSelection = RoundTrip(ClipboardSender.Capture(data)());
        Check(fileSelection.Files!.SequenceEqual(files) && fileSelection.Png == null, "Files before previews");
        Reject(() => ClipboardSender.Capture(new DataObject()));
        Reject(() => DropPayload.FromPng([1, 2, 3]));
        Reject(() => DropPayload.FromPng(image.Png!.Take(image.Png!.Length - 1).ToArray()));
        Reject(() => DropPayload.ReadFrom(new MemoryStream(BitConverter.GetBytes(DropPayload.MaxPng + 3))));
    }

    static void Folders()
    {
        var fixture = Path.Combine(AppContext.BaseDirectory, "zip-" + Guid.NewGuid().ToString("N"));
        var folder = Path.Combine(fixture, "资料 1");
        Directory.CreateDirectory(Path.Combine(folder, "空目录"));
        Directory.CreateDirectory(Path.Combine(folder, "nested"));
        File.WriteAllText(Path.Combine(folder, "nested", "中文.txt"), "sample");
        var archive = new FolderArchive(folder);
        Check(archive.Name == "资料 1.zip", "Folder ZIP name");
        using var reader = Process.Start(new ProcessStartInfo(Application.ExecutablePath, "--read-zip")
        {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true
        })!;
        using (var pipe = reader.StandardInput.BaseStream) archive.WriteTo(pipe);
        Check(reader.WaitForExit(10000) && reader.ExitCode == 0, "Non-seekable ZIP stream");
        string[] mixed = ["a.txt", "b.png", folder, "c.txt", folder];
        var batches = Program.Batches(mixed, Directory.Exists).ToArray();
        Check(batches.Length == 4 && batches[0].Length == 2 && batches[1].Single() == folder &&
              batches.SelectMany(b => b).SequenceEqual(mixed), "Separate ZIPs preserve mixed selection order");
        try
        {
            FolderArchive.CheckAttributes(FileAttributes.Directory | FileAttributes.ReparsePoint);
            throw new Exception("Reparse point accepted");
        }
        catch (FolderArchive.Unsupported) { }
    }

    static void Picker()
    {
        // A noisy bitmap produces a PNG larger than the text/path pipe limit.
        using var bitmap = new Bitmap(1800, 1600);
        var pixels = bitmap.LockBits(new Rectangle(Point.Empty, bitmap.Size),
            System.Drawing.Imaging.ImageLockMode.WriteOnly, bitmap.PixelFormat);
        try
        {
            var buffer = new byte[pixels.Stride * pixels.Height];
            new Random(42).NextBytes(buffer);
            Marshal.Copy(buffer, 0, pixels.Scan0, buffer.Length);
        }
        finally { bitmap.UnlockBits(pixels); }
        var picture = ClipboardSender.Capture(new DataObject(DataFormats.Bitmap, bitmap))();
        Check(picture.Png!.Length > 8 * 1024 * 1024, "Large PNG fixture");
        using var imageReader = Process.Start(new ProcessStartInfo(Application.ExecutablePath, "--read-image")
        {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true
        })!;
        using (var pipe = imageReader.StandardInput.BaseStream) picture.WriteTo(pipe);
        Check(imageReader.WaitForExit(10000) && imageReader.ExitCode == 0, "Binary PNG through stdin");

        // Exercise a real pipe with a message larger than its buffer.
        using var reader = Process.Start(new ProcessStartInfo(Application.ExecutablePath, "--read")
        {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true
        })!;
        using (var pipe = reader.StandardInput.BaseStream) DropPayload.FromText(MaxText).WriteTo(pipe);
        Check(reader.WaitForExit(10000) && reader.ExitCode == 0, "Maximum UTF-8 text through stdin");

        // Test the actual WinExe entry point. Invalid input must never reach
        // device discovery, open a picker or be treated as a filesystem path.
        int Run(string args, byte[] input)
        {
            using var proc = Process.Start(new ProcessStartInfo(typeof(Program).Assembly.Location, args)
            {
                UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true
            })!;
            using (var pipe = proc.StandardInput.BaseStream) pipe.Write(input, 0, input.Length);
            Check(proc.WaitForExit(10000), "Picker did not reject invalid arguments");
            return proc.ExitCode;
        }
        Check(Run("--pick " + Guid.NewGuid().ToString("N"), []) == 2, "Legacy picker argument");
        Check(Run("--pick", [4, 0, 0, 0, (byte)'T', 0, 65]) == 1, "Truncated picker pipe");
        Check(Run("--pick", [4, 0, 0, 0, (byte)'P', 0, 137, 80]) == 1, "Invalid PNG pipe");
        // Resolve the real native entry point without displaying a dialog.
        Marshal.Prelink(typeof(Program).GetMethod("NativeMessageBox", BindingFlags.Static | BindingFlags.NonPublic)!);
    }

    static void DragTiming()
    {
        var drag = new TrayDrag();
        Check(drag.Poll(true, Point.Empty, new Size(4, 4), false, 0, dragStarted: true)
              == TrayDrag.Action.Locate, "System drag event before first mouse sample");
        drag.Located(0);
        Check(drag.Poll(true, Point.Empty, Size.Empty, false, 450) == TrayDrag.Action.None &&
              drag.Poll(true, Point.Empty, Size.Empty, false, 500) == TrayDrag.Action.Locate,
              "Reuse the known slot for a bounded interval");
        drag.Defer();
        Check(drag.Poll(true, Point.Empty, Size.Empty, false, 520) == TrayDrag.Action.Locate,
            "Approaching the tray after a deferred lookup has no retry delay");
        drag.Reset();
        TrayDrag.Action Poll(long ms, int x, bool down = true, bool hover = false) =>
            drag.Poll(down, new Point(x, 0), new Size(4, 4), hover, ms);
        Check(Poll(0, 0) == TrayDrag.Action.None && Poll(30, 4) == TrayDrag.Action.None &&
              Poll(60, 4, false) == TrayDrag.Action.None, "Click does not arm");
        Poll(90, 0);
        Check(Poll(120, 10) == TrayDrag.Action.Locate && Poll(150, 10) == TrayDrag.Action.None &&
              Poll(390, 10) == TrayDrag.Action.Locate, "Retry missing icon while stationary");
        Check(Poll(690, 10, true, true) == TrayDrag.Action.None, "Stable OLE hover");
        Check(Poll(720, 10, false, true) == TrayDrag.Action.None &&
              Poll(750, 10, false, true) == TrayDrag.Action.None, "Wait for pending OLE drop");
        drag.Reset(); // Drop arrived.
        Check(Poll(780, 10, false) == TrayDrag.Action.None, "Drop already handled");
        Poll(810, 0);
        Poll(840, 10);
        Poll(870, 10, false, true);
        Check(Poll(1140, 10, false, true) == TrayDrag.Action.Disarm, "Missing callback times out");
        Poll(1170, 0);
        Poll(1200, 10);
        Check(Poll(1230, 10, false) == TrayDrag.Action.Disarm, "Release away from icon");
        Poll(1260, 0);
        Poll(1290, 10);
        Poll(1320, 10, false, true);
        Check(Poll(1350, 20) == TrayDrag.Action.Disarm &&
              Poll(1380, 20) == TrayDrag.Action.None &&
              Poll(1410, 30) == TrayDrag.Action.Locate, "New drag during pending release");
    }

    static void ListenerRecovery()
    {
        int main = Environment.CurrentManagedThreadId;
        int failed = 0, restarted = 0;
        using var drop = new TrayDrop(() =>
        {
            int current = Environment.CurrentManagedThreadId;
            if (current == main) return false;
            if (Interlocked.CompareExchange(ref failed, current, 0) == 0)
                throw new InvalidOperationException("Simulated timer failure");
            if (current != failed) Interlocked.Exchange(ref restarted, 1);
            return true;
        });
        var clock = Stopwatch.StartNew();
        while (Volatile.Read(ref restarted) == 0 && clock.ElapsedMilliseconds < 8000)
        {
            Application.DoEvents();
            Thread.Sleep(15);
        }
        Check(restarted == 1, "A failed tray listener must restart on a new STA");
    }

    static void Drops()
    {
        foreach (int width in new[] { 24, 32, 48, 72 })
        {
            var slot = new Rectangle(-100, 200, width, width * 3 / 2);
            var badge = SendBadge.BadgeBounds(slot);
            Check(slot.Contains(badge) && badge.Height < slot.Height, "Inset badge");
            Check(Math.Abs(badge.Top - slot.Top - (slot.Bottom - badge.Bottom)) <= 1 &&
                  Math.Abs(badge.Left - slot.Left - (slot.Right - badge.Right)) <= 1, "Centered badge");
        }
        var icon = new Rectangle(-100, 200, 32, 32);
        Check(TrayDropContext.SameTarget(icon, icon), "Unchanged slot");
        Check(!TrayDropContext.SameTarget(icon, Rectangle.Empty) &&
              !TrayDropContext.SameTarget(icon, new Rectangle(-99, 200, 32, 32)), "Moved or missing slot");
        Check(DropOverlay.MatchesName("Tailscale") && DropOverlay.MatchesName("Tailscale: Connected") &&
              !DropOverlay.MatchesName("Other Tailscale") && !DropOverlay.MatchesName("Tailscale Helper"), "Icon name");
        var data = new DataObject();
        data.SetText("sample");
        int sta = Environment.CurrentManagedThreadId;
        var result = new TaskCompletionSource<bool>();
        DragDropEffects Drop(int x, int y, DragDropEffects allowed = DragDropEffects.Copy)
        {
            var e = new DragEventArgs(data, 0, x, y, allowed, DragDropEffects.Copy);
            TrayDropContext.Dispatch(icon, e, payload =>
                result.TrySetResult(payload.Text == "sample" && Environment.CurrentManagedThreadId != sta));
            return e.Effect;
        }
        Check(Drop(-101, 210) == DragDropEffects.None && Drop(-68, 210) == DragDropEffects.None &&
              Drop(-90, 199) == DragDropEffects.None && Drop(-90, 232) == DragDropEffects.None, "Outside icon edges");
        Check(Drop(-90, 210, DragDropEffects.Move) == DragDropEffects.None, "Move-only source");
        Check(Drop(-100, 200) == DragDropEffects.Copy, "Icon hit");
        Check(result.Task.Wait(5000) && result.Task.Result, "Drop delivery must run off the STA");

        string[] files = [Path.GetFullPath("one two.txt"), Path.GetFullPath("中文.txt")];
        var fileDrop = new DragEventArgs(new DataObject(DataFormats.FileDrop, files),
            0, -90, 210, DragDropEffects.Copy | DragDropEffects.Move, DragDropEffects.None);
        var received = new TaskCompletionSource<bool>();
        TrayDropContext.Dispatch(icon, fileDrop, payload =>
            received.TrySetResult(payload.Files?.SequenceEqual(files) == true));
        Check(fileDrop.Effect == DragDropEffects.Copy && received.Task.Wait(5000) &&
              received.Task.Result, "Copy all dropped files in order");
    }

    [DllImport("user32.dll")]
    static extern bool PostMessage(IntPtr window, int message, IntPtr w, IntPtr l);

    static void ShortcutEditing()
    {
        using var field = new ShortcutField();
        int changed = 0, invalid = 0, saved = 0, cancelled = 0;
        field.Changed += () => changed++;
        field.InvalidKey += () => invalid++;
        field.Confirmed += () => saved++;
        field.Cancelled += () => cancelled++;
        var method = typeof(ShortcutField).GetMethod("ProcessCmdKey", BindingFlags.Instance | BindingFlags.NonPublic)!;
        void Press(Keys keys)
        {
            var message = Message.Create(field.Handle, 0x100, (IntPtr)(int)(keys & Keys.KeyCode), IntPtr.Zero);
            Check((bool)method.Invoke(field, [message, keys])!, "Capture key in the editor");
        }
        Press(Keys.Control | Keys.Shift | Keys.C);
        Check(field.Code == SendShortcut.Default && field.Text == "Ctrl + Shift + C", "Record default shortcut");
        Press(Keys.Control | Keys.Alt | Keys.D8);
        Check(field.Code == (56 << 16 | 3) && field.Text == "Ctrl + Alt + 8", "Record digit");
        Press(Keys.Alt | Keys.Shift | Keys.F11);
        Check(field.Code == (122 << 16 | 5) && field.Text == "Alt + Shift + F11", "Record function key");
        Press(Keys.Control | Keys.ControlKey);
        Press(Keys.A);
        Press(Keys.Shift | Keys.B);
        Press(Keys.Control | Keys.F12);
        Check(invalid == 3 && changed == 3 && field.Text == "Alt + Shift + F11", "Invalid keys preserve selection");
        Press(Keys.Enter);
        Press(Keys.Escape);
        Check(saved == 1 && cancelled == 1, "Save and cancel commands");
    }

    static void Shortcuts()
    {
        Check(SendShortcut.Default == (67 << 16 | 6) && SendShortcut.Valid(SendShortcut.Default),
            "Default Ctrl+Shift+C");
        Check(SendShortcut.Valid(0) && !SendShortcut.Valid(67 << 16) &&
            !SendShortcut.Valid(67 << 16 | 8) && !SendShortcut.Valid(123 << 16 | 6),
            "Off, bare keys, invalid modifiers and reserved F12");
        int hits = 0;
        // The guard always rejects delivery. No clipboard access or keyboard input.
        using var first = new SendShortcut(() => { hits++; return false; }, Guid.NewGuid().ToString());
        using var other = new SendShortcut(() => false, Guid.NewGuid().ToString());
        var codes = Enumerable.Range(112, 11).Select(k => k << 16 | 7).ToArray();
        int a = codes.First(first.Apply);
        int b = codes.First(other.Apply);
        Check(a != b && !first.Apply(b) && !other.Apply(a), "Conflict preserves both bindings");
        void Notify(int id, int code)
        {
            Check(PostMessage(first.Handle, 0x0312, new IntPtr(id), new IntPtr(code)), "Post WM_HOTKEY");
            Application.DoEvents();
        }
        Notify(1, a);
        Check(hits == 1, "Current hotkey recognized");
        Check(other.Apply(0) && first.Apply(b) && other.Apply(a), "Rebind releases old shortcut");
        Notify(1, a);
        Notify(2, b);
        Check(hits == 2 && first.Apply(0), "Ignore stale shortcut");
        Notify(2, b);
        Check(hits == 2, "Disabled shortcut");
    }

    static void PickerControls()
    {
        // Exercise selection without showing the dialog or querying Tailscale.
        using var form = Program.CreatePicker(DropPayload.FromText("sample"));
        var list = form.Controls.OfType<ListBox>().Single();
        var send = (Button)form.AcceptButton!;
        Check(!send.Enabled && form.CancelButton is Button { DialogResult: DialogResult.Cancel },
            "Picker requires selection and supports Escape");
        var phone = new Program.Node { HostName = "Test phone", TailscaleIPs = ["100.64.0.2"] };
        list.Items.Add(phone);
        list.SelectedIndex = 0;
        Check(send.Enabled && list.SelectedItem == phone, "Send targets the selected device");
        list.ClearSelected();
        Check(!send.Enabled, "Clearing selection disables Send");
    }

    static void Devices()
    {
        Reject(() => Program.ParseStatus("""{"Self":null}"""));
        var network = Program.ParseStatus("""
            {"Self":{"UserID":7,"TailscaleIPs":["100.64.0.1"]},"Peer":{
                "node":{"ID":"abc","OS":"android","Online":true,"UserID":7,"TailscaleIPs":["100.64.0.2"]}}}
            """);
        var phone = network.Phones.Single();
        string key = phone.Key;
        Check(network.Resolve(phone.Ip) == null, "IP-only defaults must be ignored");
        phone.TailscaleIPs = ["100.64.0.3"];
        Check(network.Resolve(key)?.Ip == "100.64.0.3", "Changed address");
        phone.ID = "xyz";
        Check(network.Resolve(key) == null, "Address reassigned");
        phone.ID = "abc";
        phone.Online = false;
        Check(network.Resolve(key) == null, "Offline phone");
        phone.Online = true;
        network.Self.UserID = phone.UserID = 8;
        Check(network.Resolve(key) == null, "Switched accounts");
        phone.ID = null;
        Check(!network.Phones.Any(), "Missing stable ID");
    }

    [STAThread]
    static void Main(string[] args)
    {
        if (args.Length == 1 && args[0] == "--read-zip")
        {
            using var input = Console.OpenStandardInput();
            using var zip = new ZipArchive(input, ZipArchiveMode.Read);
            Check(zip.GetEntry("资料 1/空目录/") != null, "Empty subdirectory");
            using var text = new StreamReader(zip.GetEntry("资料 1/nested/中文.txt")!.Open());
            Check(text.ReadToEnd() == "sample", "Nested ZIP entry");
            return;
        }
        if (args.Length == 1 && args[0] == "--read-image")
        {
            using var input = Console.OpenStandardInput();
            using var png = new MemoryStream(DropPayload.ReadFrom(input).Png!);
            using var image = new Bitmap(png);
            Check(image.Size == new Size(1800, 1600), "Large PNG pipe contents");
            return;
        }
        if (args.Length == 1 && args[0] == "--read")
        {
            using var input = Console.OpenStandardInput();
            Check(Console.IsInputRedirected && DropPayload.ReadFrom(input).Text == MaxText, "Pipe contents");
            return;
        }
        Payloads();
        ClipboardFormats();
        Folders();
        Picker();
        PickerControls();
        DragTiming();
        ListenerRecovery();
        ShortcutEditing();
        Shortcuts();
        Drops();
        Devices();
        Console.WriteLine("Windows clipboard formats, folder ZIPs, picker, drag-and-drop, shortcuts and default device: PASS");
    }
}
