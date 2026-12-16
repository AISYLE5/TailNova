// SPDX-License-Identifier: BSD-3-Clause
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using Microsoft.Win32;
using static Program;

internal sealed class Receiver : ApplicationContext
{
    [DllImport("shell32.dll", PreserveSig = false)]
    static extern void SHGetKnownFolderPath(in Guid id, uint flags, IntPtr token,
        [MarshalAs(UnmanagedType.LPWStr)] out string path);

    readonly NotifyIcon icon = new() { Icon = SystemIcons.Information, Text = "TailBridge", Visible = true };
    readonly System.Windows.Forms.Timer timer = new() { Interval = 500 };
    readonly EventWaitHandle stop;
    readonly string directory;
    FileSystemWatcher? watcher;
    int dirty = 1, ticks;
    volatile bool locked;
    static readonly Regex Pattern = new(@"\ATBCLIP2-([a-f0-9]{32})\.tbclip\z");

    internal static string Downloads()
    {
        SHGetKnownFolderPath(new Guid("374DE290-123F-4565-9164-39C4925E467B"), 0, IntPtr.Zero, out string path);
        return path;
    }

    internal Receiver(EventWaitHandle stop)
    {
        this.stop = stop;
        directory = Downloads();
        SystemEvents.SessionSwitch += OnSession;
        timer.Tick += Tick;
        timer.Start();
    }

    void OnSession(object sender, SessionSwitchEventArgs e)
    {
        if (e.Reason is SessionSwitchReason.SessionLock or SessionSwitchReason.ConsoleDisconnect
            or SessionSwitchReason.RemoteDisconnect) locked = true;
        if (e.Reason is SessionSwitchReason.SessionUnlock or SessionSwitchReason.ConsoleConnect
            or SessionSwitchReason.RemoteConnect) { locked = false; Interlocked.Exchange(ref dirty, 1); }
    }

    void Changed(object sender, FileSystemEventArgs e) => Interlocked.Exchange(ref dirty, 1);

    void Tick(object? sender, EventArgs e)
    {
        if (stop.WaitOne(0)) { ExitThread(); return; }
        if (locked || (Interlocked.Exchange(ref dirty, 0) == 0 && ++ticks < 10)) return;
        ticks = 0;
        try
        {
            if (watcher == null)
            {
                watcher = new FileSystemWatcher(directory, "TBCLIP2-*.tbclip");
                watcher.Created += Changed;
                watcher.Renamed += Changed;
                watcher.EnableRaisingEvents = true;
            }
            foreach (var path in Directory.EnumerateFiles(directory, "TBCLIP2-*.tbclip")
                .OrderByDescending(File.GetLastWriteTimeUtc))
            {
                try { ProcessFile(path); }
                catch (Exception) { /* Untrusted or incomplete files stay untouched. */ }
            }
        }
        catch (IOException) { watcher?.Dispose(); watcher = null; }
        catch (UnauthorizedAccessException) { }
    }

    void ProcessFile(string path)
    {
        var match = Pattern.Match(Path.GetFileName(path));
        if (!match.Success || File.GetAttributes(path).HasFlag(FileAttributes.ReparsePoint)) return;
        // Hold a non-shared handle while verifying and writing. Never process partial downloads.
        using (var stream = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.None))
        {
            if (stream.Length is < 80 or > 350000) return;
            byte[] bytes = new byte[stream.Length];
            int offset = 0;
            while (offset < bytes.Length)
            {
                int count = stream.Read(bytes, offset, bytes.Length - offset);
                if (count == 0) return;
                offset += count;
            }
            var clip = Wire.Open(Wire.Utf8.GetString(bytes), match.Groups[1].Value, Key);
            long now = Wire.Now;
            if (clip.Time > now + 15000) return;
            if (Wire.Fresh(clip.Time, Last, now))
            {
                var data = new DataObject();
                data.SetText(clip.Text, TextDataFormat.UnicodeText);
                data.SetData("ExcludeClipboardContentFromMonitorProcessing", false, new MemoryStream(new byte[4]));
                Clipboard.SetDataObject(data, true, 5, 100);
                Last = clip.Time;
                icon.ShowBalloonTip(3000, "TailBridge", T($"已复制来自 {clip.Sender} 的文本",
                    $"Copied text from {clip.Sender}"), ToolTipIcon.Info);
            }
        }
        // Keep user files recoverable. Only authenticated transport files leave Downloads.
        string recovery = Directory.Exists(@"D:\DELETE") ? @"D:\DELETE" :
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "TailBridge", "Consumed");
        Directory.CreateDirectory(recovery);
        File.Move(path, Path.Combine(recovery, $"TBCLIP2-{Guid.NewGuid():N}.used"));
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            SystemEvents.SessionSwitch -= OnSession;
            timer.Dispose();
            watcher?.Dispose();
            icon.Dispose();
        }
        base.Dispose(disposing);
    }
}
