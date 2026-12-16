// SPDX-License-Identifier: BSD-3-Clause
using System.Diagnostics;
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

    static void Picker()
    {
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
        // Resolve the real native entry point without displaying a dialog.
        Marshal.Prelink(typeof(Program).GetMethod("NativeMessageBox", BindingFlags.Static | BindingFlags.NonPublic)!);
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
        if (args.Length == 1 && args[0] == "--read")
        {
            using var input = Console.OpenStandardInput();
            Check(Console.IsInputRedirected && DropPayload.ReadFrom(input).Text == MaxText, "Pipe contents");
            return;
        }
        Payloads();
        Picker();
        Drops();
        Devices();
        Console.WriteLine("Windows picker, drag-and-drop and default device: PASS");
    }
}
