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

    readonly System.Windows.Forms.Timer timer = new() { Interval = 500 };
    readonly EventWaitHandle stop;
    readonly string directory;
    FileSystemWatcher? watcher;
    int dirty = 1, ticks, watcherFailed;
    bool pending, scanning;
    volatile bool locked;
    internal bool Locked => locked;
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

    async void Tick(object? sender, EventArgs e)
    {
        if (stop.WaitOne(0)) { ExitThread(); return; }
        if (locked || scanning) return;
        if (Interlocked.Exchange(ref watcherFailed, 0) != 0)
        {
            watcher?.Dispose();
            watcher = null;
        }
        // Keep the five-second retry for incomplete files or a broken watcher.
        // With a healthy, idle watcher only rescan every 30 seconds.
        int interval = pending || watcher == null ? 10 : 60;
        if (Interlocked.Exchange(ref dirty, 0) == 0 && ++ticks < interval) return;
        ticks = 0;
        scanning = true;
        try
        {
            if (watcher == null)
            {
                watcher = new FileSystemWatcher(directory, "TBCLIP2-*.tbclip");
                watcher.Created += Changed;
                watcher.Renamed += Changed;
                watcher.Error += (_, _) =>
                {
                    Interlocked.Exchange(ref watcherFailed, 1);
                    Interlocked.Exchange(ref dirty, 1);
                };
                watcher.EnableRaisingEvents = true;
            }
            pending = false;
            foreach (var path in Directory.EnumerateFiles(directory, "TBCLIP2-*.tbclip")
                .OrderByDescending(File.GetLastWriteTimeUtc))
            {
                if (locked || stop.WaitOne(0)) break;
                try { await ProcessFile(path); }
                catch (Exception) { /* Untrusted or incomplete files stay untouched. */ }
                if (File.Exists(path)) pending = true;
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            watcher?.Dispose();
            watcher = null;
        }
        finally { scanning = false; }
    }

    // Only a locally issued, single-use challenge can authorize a clipboard write.
    readonly Dictionary<string, (string Phone, string Pc, string Request, long Time, byte[] Key, string Node)> issued = new();
    readonly Wire.History history = new();
    long nextRequest;

    internal static string ReadFile(string path, int max)
    {
        if (File.GetAttributes(path).HasFlag(FileAttributes.ReparsePoint)) throw new InvalidDataException();
        using var stream = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.None);
        if (stream.Length < 1 || stream.Length > max) throw new InvalidDataException();
        byte[] bytes = new byte[stream.Length];
        int offset = 0;
        while (offset < bytes.Length)
        {
            int n = stream.Read(bytes, offset, bytes.Length - offset);
            if (n == 0) throw new EndOfStreamException();
            offset += n;
        }
        return Wire.Utf8.GetString(bytes);
    }

    async Task ProcessFile(string path)
    {
        var match = Pattern.Match(Path.GetFileName(path));
        if (!match.Success) return;
        string id = match.Groups[1].Value;
        long now = Wire.Now;
        foreach (var old in issued.Where(p => !Wire.Fresh(p.Value.Time, 0, now)).ToArray())
            issued.Remove(old.Key);
        string raw = ReadFile(path, 350000);
        if (Wire.Control(raw, id, out var phone, out var pc, out var replyId, out var modulus))
        {
            // The PC receiver only handles Android-issued challenges.
            if (replyId != "" || issued.Count >= 64 || now < nextRequest ||
                issued.Values.Any(v => v.Request == id)) return;
            nextRequest = now + 1000;
            // Keep the STA available for WM_HOTKEY and clipboard writes.
            string? node = await Task.Run(() => PhoneKey(phone, pc));
            if (node == null || locked || stop.WaitOne(0)) return;
            string dataId = Guid.NewGuid().ToString("N");
            byte[] key = Wire.RandomBytes(32);
            issued[dataId] = (phone, pc, id, now, key, node);
            try { await Task.Run(() => Transfer(phone, id, Wire.Reply(id, pc, phone, dataId, key, modulus))); }
            catch { issued.Remove(dataId); throw; }
        }
        else
        {
            if (!issued.TryGetValue(id, out var entry)) return;
            var clip = Wire.Open(raw, id, (from, to) =>
                from == entry.Phone && to == entry.Pc ? entry.Key : throw new InvalidDataException());
            if (clip.Time > now + 15000 || locked) return;
            if (history.Accepts(entry.Node, clip.Time, now))
            {
                var data = new DataObject();
                data.SetText(clip.Text, TextDataFormat.UnicodeText);
                data.SetData("ExcludeClipboardContentFromMonitorProcessing", false, new MemoryStream(new byte[4]));
                Clipboard.SetDataObject(data, true, 5, 100);
                history.Delivered(entry.Node, clip.Time);
            }
            issued.Remove(id);
        }
        Archive(path);
    }

    internal static void Archive(string path)
    {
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
        }
        base.Dispose(disposing);
    }
}
