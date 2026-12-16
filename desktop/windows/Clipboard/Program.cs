// SPDX-License-Identifier: BSD-3-Clause
using Microsoft.Win32;
using System.Security.Cryptography;
using System.Diagnostics;
using System.Text;
using System.Runtime.Serialization.Json;
using System.Net;
using System.Runtime.InteropServices;

internal static class Program
{
    const string Name = "TailBridge Clipboard";
    const string Run = @"Software\Microsoft\Windows\CurrentVersion\Run";
    const string Data = @"Software\TailBridge\Clipboard2";
    const string Stop = @"Local\TailBridge.Clipboard2.Stop";
    static readonly string[] Menus = {
        @"Software\Classes\Directory\Background\shell\TailBridgeClip2",
        @"Software\Classes\DesktopBackground\Shell\TailBridgeClip2"
    };
    static readonly string Exe = Application.ExecutablePath;
    static readonly string Cli = Path.Combine(Environment.GetFolderPath(
        Environment.SpecialFolder.ProgramFiles), @"Tailscale\tailscale.exe");
    static RegistryKey Settings => Registry.CurrentUser.CreateSubKey(Data);
    internal static bool Chinese => System.Globalization.CultureInfo.CurrentUICulture
        .Name.StartsWith("zh", StringComparison.OrdinalIgnoreCase);
    internal static string T(string zh, string en) => Chinese ? zh : en;

    [DllImport("user32.dll", EntryPoint = "MessageBoxW", ExactSpelling = true, CharSet = CharSet.Unicode)]
    static extern int NativeMessageBox(IntPtr owner, string text, string caption, uint type);

    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
    [DllImport("user32.dll")] static extern bool AttachThreadInput(uint from, uint to, bool attach);
    [DllImport("user32.dll")] static extern bool BringWindowToTop(IntPtr window);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr window);

    // Windows only lets the foreground process take focus. Borrow that state
    // for this call so a picker opened from a background receiver is visible.
    static void ForceForeground(IntPtr window)
    {
        uint self = GetCurrentThreadId();
        uint foreground = GetWindowThreadProcessId(GetForegroundWindow(), out _);
        bool attached = foreground != 0 && foreground != self && AttachThreadInput(foreground, self, true);
        try
        {
            BringWindowToTop(window);
            SetForegroundWindow(window);
        }
        finally
        {
            if (attached) AttachThreadInput(foreground, self, false);
        }
    }

    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();

    // Feedback for background sends comes to the front when it appears, then
    // behaves like a normal window so other applications can cover it.
    internal static void ShowMessage(string text, bool error = false) =>
        NativeMessageBox(IntPtr.Zero, text, "TailBridge", 0x00010000 /* MB_SETFOREGROUND */ |
            (error ? 0x10u /* MB_ICONERROR */ : 0x40u /* MB_ICONINFORMATION */));

    [STAThread]
    static void Main(string[] args)
    {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        string mode = args.FirstOrDefault() ?? "--menu";
        try
        {
            switch (mode)
            {
                case "--check":
                    // No UI, registration, data transfer or access to clipboard contents.
                    if (Status().Self.Ip == "" || !Directory.Exists(Receiver.Downloads()))
                        throw new InvalidOperationException();
                    break;
                case "--receive":
                    using (var guard = new Mutex(true, @"Local\TailBridge.Clipboard2", out bool first))
                    {
                        if (!first) return;
                        using var stop = new EventWaitHandle(false, EventResetMode.ManualReset, Stop);
                        using var drop = new TrayDrop(() => stop.WaitOne(0));
                        using var receiver = new Receiver(stop);
                        Application.Run(receiver);
                    }
                    break;
                case "--install": Install(); break;
                case "--uninstall": Uninstall(); break;
                case "--send":
                    var text = Clipboard.GetText(TextDataFormat.UnicodeText);
                    if (!Deliver(DropPayload.FromText(text))) Environment.ExitCode = 1;
                    break;
                case "--sendfiles":
                    if (!Deliver(DropPayload.FromFiles(args.Skip(1).ToArray()))) Environment.ExitCode = 1;
                    break;
                case "--pick" when args.Length == 1 && Console.IsInputRedirected:
                    DropPayload payload;
                    using (var input = Console.OpenStandardInput()) payload = DropPayload.ReadFrom(input);
                    Choose(payload);
                    break;
                case "--menu": Menu(); break;
                default: Environment.ExitCode = 2; break;
            }
        }
        catch (Exception)
        {
            Environment.ExitCode = 1;
            if (mode == "--send") ShowMessage(InvalidText, true);
            if (mode == "--sendfiles") ShowMessage(InvalidFiles, true);
        }
    }

    static void Menu()
    {
        using var f = new Form { Text = Name, ClientSize = new(390, 348),
            StartPosition = FormStartPosition.CenterScreen, FormBorderStyle = FormBorderStyle.FixedDialog,
            MaximizeBox = false, MinimizeBox = false };
        var description = new Label { Left = 16, Top = 14, Width = 358, Height = 84,
            Text = T("安装后启用后台接收和右键发送剪贴板，还可把文件或文本拖到 Tailscale 托盘图标上松手发送。",
                "Install to enable background receiving and context-menu clipboard sending. You can also drop files or text on the Tailscale tray icon to send them.") };
        var install = new Button { Left = 16, Top = 104, Width = 172, Height = 38,
            Text = T("安装插件", "Install plugin") };
        var uninstall = new Button { Left = 202, Top = 104, Width = 172, Height = 38,
            Text = T("卸载插件", "Uninstall plugin") };
        var status = new Label { Left = 16, Top = 150, Width = 358, Height = 24 };
        var targetLabel = new Label { Left = 16, Top = 184, Width = 358, Height = 22,
            Text = T("默认发送设备", "Default send device") };
        var target = new ComboBox { Left = 16, Top = 208, Width = 272, Height = 28,
            DropDownStyle = ComboBoxStyle.DropDownList, IntegralHeight = false };
        var refresh = new Button { Left = 294, Top = 206, Width = 80, Height = 30,
            Text = T("刷新", "Refresh") };
        var targetHint = new Label { Left = 16, Top = 244, Width = 358, Height = 92 };
        void UpdateStatus() => status.Text = Installed()
            ? T("状态：已安装", "Status: Installed")
            : T("状态：未安装", "Status: Not installed");
        void RunAction(Action action)
        {
            try { action(); UpdateStatus(); }
            catch { status.Text = T("操作失败，请检查当前用户的注册表权限。", "Operation failed. Check registry permissions for this user."); }
        }
        install.Click += (_, _) => RunAction(Install);
        bool loadFailed = false;
        void UpdateTargetHint()
        {
            if (loadFailed)
            {
                targetHint.Text = T("无法读取 Tailscale 设备列表，请检查 Tailscale 后点“刷新”。",
                    "Could not read the Tailscale device list. Check Tailscale and press Refresh.");
                return;
            }
            targetHint.Text = target.SelectedItem is TargetChoice { Key.Length: > 0 } choice ?
                T($"已保存 {choice.Text}。拖放和右键发送会直接发往该手机，离线时仍会弹出选择窗口。",
                    $"Saved {choice.Text}. Drag-and-drop and context-menu sends go straight to this phone. If it is offline, the picker still appears.") :
                T("未设默认设备：拖放和右键发送时每次弹出设备选择。",
                    "No default: drag-and-drop and context-menu sends ask for a phone each time.");
        }

        async Task LoadTargets()
        {
            target.Enabled = refresh.Enabled = false;
            targetHint.Text = T("正在读取设备列表…", "Loading devices…");
            Network? network = null;
            try { network = await Task.Run(Status); }
            catch (Exception) { /* Keep the saved choice available for clearing. */ }
            if (f.IsDisposed || !f.Visible) return;

            loadFailed = network == null;
            target.Items.Clear();
            target.Items.Add(new TargetChoice("", T("每次询问（不设默认设备）", "Ask every time (no default)")));
            string saved;
            try { saved = DefaultPeer; }
            catch (Exception)
            {
                targetHint.Text = T("无法读取默认设备，请检查注册表权限。", "Cannot read the default. Check registry permissions.");
                refresh.Enabled = true;
                return;
            }
            int selected = 0;
            if (network != null)
            {
                foreach (var peer in network.Phones)
                {
                    int index = target.Items.Add(new TargetChoice(peer.Key, peer.Display));
                    if (peer.Key == saved) selected = index;
                }
            }
            if (saved != "" && selected == 0)
            {
                var old = network?.Peer?.Values.FirstOrDefault(p => p.Key == saved);
                selected = target.Items.Add(new TargetChoice(saved,
                    $"{old?.HostName ?? T("已保存设备", "Saved phone")}  [{T("当前离线或不可用", "offline or unavailable")}]"));
            }
            target.SelectedIndex = selected;
            target.Enabled = refresh.Enabled = true;
            UpdateTargetHint();
        }

        target.SelectionChangeCommitted += (_, _) =>
        {
            if (target.SelectedItem is not TargetChoice choice) return;
            try
            {
                DefaultPeer = choice.Key;
                UpdateTargetHint();
            }
            catch (Exception)
            {
                targetHint.Text = T("保存失败，请检查当前用户的注册表权限。",
                    "Could not save the default. Check registry permissions for this user.");
            }
        };
        uninstall.Click += async (_, _) =>
        {
            RunAction(Uninstall);
            if (refresh.Enabled) await LoadTargets();
        };
        refresh.Click += async (_, _) => await LoadTargets();
        f.Shown += async (_, _) => await LoadTargets();
        f.Controls.AddRange([description, install, uninstall, status, targetLabel, target, refresh, targetHint]);
        UpdateStatus();
        f.ShowDialog();
    }

    sealed class TargetChoice(string key, string text)
    {
        internal string Key => key;
        internal string Text => text;
        public override string ToString() => Text;
    }

    static void Install()
    {
        // Register a quiet receiver and an explicit user-invoked send command.
        using var run = Registry.CurrentUser.CreateSubKey(Run);
        run.SetValue(Name, $"\"{Exe}\" --receive");
        foreach (var path in Menus)
        {
            using var menu = Registry.CurrentUser.CreateSubKey(path);
            menu.SetValue("", T("通过 TailBridge 发送剪贴板", "Send clipboard via TailBridge"));
            menu.SetValue("Icon", Exe);
            using var command = menu.CreateSubKey("command");
            command.SetValue("", $"\"{Exe}\" --send");
        }
        StartReceiver();
    }

    static void Uninstall()
    {
        using var run = Registry.CurrentUser.OpenSubKey(Run, true);
        run?.DeleteValue(Name, false);
        RemoveMenus();
        if (EventWaitHandle.TryOpenExisting(Stop, out var stop)) { using (stop) stop.Set(); }
        Registry.CurrentUser.DeleteSubKeyTree(Data, false);
    }

    static bool Installed()
    {
        using var run = Registry.CurrentUser.OpenSubKey(Run);
        return run?.GetValue(Name) is string;
    }

    static void RemoveMenus()
    {
        foreach (var path in Menus) Registry.CurrentUser.DeleteSubKeyTree(path, false);
    }

    static void StartReceiver() => Process.Start(new ProcessStartInfo(Exe, "--receive") {
        UseShellExecute = true, WindowStyle = ProcessWindowStyle.Hidden
    });

    static string Call(string? input, int timeoutMs, params string[] args)
    {
        var info = new ProcessStartInfo(Cli) {
            RedirectStandardInput = true, UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true,
            RedirectStandardError = true, StandardOutputEncoding = Encoding.UTF8
        };
        // Only fixed CLI switches, generated names, canonical addresses and
        // file paths chosen by the user. Every argument is quoted.
        info.Arguments = string.Join(" ", args.Select(Quote));
        using var proc = Process.Start(info)!;
        var output = proc.StandardOutput.ReadToEndAsync();
        var error = proc.StandardError.ReadToEndAsync();
        async Task Feed()
        {
            using var stdin = proc.StandardInput.BaseStream;
            if (input == null) return;
            byte[] bytes = Encoding.ASCII.GetBytes(input);
            await stdin.WriteAsync(bytes, 0, bytes.Length).ConfigureAwait(false);
        }
        var feed = Feed();
        if (!proc.WaitForExit(timeoutMs))
        {
            try { proc.Kill(); } catch (InvalidOperationException) { /* Already exited. */ }
            throw new TimeoutException();
        }
        feed.GetAwaiter().GetResult();
        if (proc.ExitCode != 0 || error.Result.IndexOf("failed", StringComparison.OrdinalIgnoreCase) >= 0)
            throw new IOException();
        return output.Result;
    }

    [System.Runtime.Serialization.DataContract]
    internal sealed class Node
    {
        [System.Runtime.Serialization.DataMember] public string? ID { get; set; }
        [System.Runtime.Serialization.DataMember] public string[]? TailscaleIPs { get; set; }
        [System.Runtime.Serialization.DataMember] public string? HostName { get; set; }
        [System.Runtime.Serialization.DataMember] public bool Online { get; set; }

        [System.Runtime.Serialization.DataMember] public long UserID { get; set; }
        [System.Runtime.Serialization.DataMember] public string? OS { get; set; }

        // The stable node ID survives address changes. Include the owner so a
        // profile switch can never reuse a selection from another account.
        internal string Key => UserID > 0 && !string.IsNullOrWhiteSpace(ID)
            ? FormattableString.Invariant($"{UserID}:{ID}") : "";
        internal string Display => $"{HostName}   {Ip}";

        public string Ip
        {
            get
            {
                foreach (string addr in TailscaleIPs ?? Array.Empty<string>())
                    if (IPAddress.TryParse(addr, out var ip) &&
                        ip.AddressFamily == System.Net.Sockets.AddressFamily.InterNetwork)
                        return ip.ToString();
                return "";
            }
        }
    }

    [System.Runtime.Serialization.DataContract]
    internal sealed class Network
    {
        [System.Runtime.Serialization.DataMember] public Node Self { get; set; } = null!;
        [System.Runtime.Serialization.DataMember] public Dictionary<string, Node>? Peer { get; set; }

        IEnumerable<Node> EligiblePhones => (Peer ?? new()).Values.Where(p => Eligible(this, p) && p.Key != "");
        internal IEnumerable<Node> Phones => EligiblePhones.OrderBy(p => p.HostName, StringComparer.OrdinalIgnoreCase);

        internal Node? Resolve(string key) => Self.Ip == "" ? null : EligiblePhones.FirstOrDefault(p => p.Key == key);
    }

    static Network Status() => ParseStatus(Call(null, 30000, "status", "--json"));

    internal static Network ParseStatus(string json)
    {
        var serializer = new DataContractJsonSerializer(typeof(Network),
            new DataContractJsonSerializerSettings { UseSimpleDictionaryFormat = true });
        using var input = new MemoryStream(Encoding.UTF8.GetBytes(json));
        if (serializer.ReadObject(input) is not Network { Self: not null } network)
            throw new InvalidDataException();
        return network;
    }

    static bool Eligible(Network network, Node peer) =>
        network.Self.UserID > 0 && network.Self.UserID == peer.UserID && peer.Online &&
        peer.OS == "android" && peer.Ip != "";

    internal static string? PhoneKey(string phone, string pc)
    {
        var network = Status();
        return pc == network.Self.Ip ? network.Phones.FirstOrDefault(p => p.Ip == phone)?.Key : null;
    }

    internal static void Transfer(string phone, string id, string data) =>
        Call(data, 30000, "file", "cp", "--name", $"TBCLIP2-{id}.tbclip", "-", phone + ":");

    static void SendText(string phone, string pc, string text)
    {
        string id = Guid.NewGuid().ToString("N");
        string path = Path.Combine(Receiver.Downloads(), $"TBCLIP2-{id}.tbclip");
        using var pair = new RSACng(2048);
        Transfer(phone, id, Wire.Request(id, pc, phone, pair));
        var timer = Stopwatch.StartNew();
        while (timer.ElapsedMilliseconds < 30000)
        {
            Thread.Sleep(250);
            if (!File.Exists(path)) continue;
            string raw;
            try { raw = Receiver.ReadFile(path, 512); }
            catch (IOException) { continue; }
            if (!Wire.Control(raw, id, out var sender, out var recipient, out var dataId, out var wrapped)
                || sender != phone || recipient != pc || dataId == "") throw new InvalidDataException();
            byte[] key = pair.Decrypt(wrapped, RSAEncryptionPadding.OaepSHA256);
            if (key.Length != 32) throw new InvalidDataException();
            Receiver.Archive(path);
            Transfer(phone, dataId, Wire.Seal(key, pc, phone, text, dataId));
            return;
        }
        throw new TimeoutException();
    }

    static string Quote(string arg)
    {
        if (arg.Length > 0 && arg.IndexOfAny(new[] { ' ', '\t', '"', '\n' }) < 0) return arg;
        var sb = new StringBuilder("\"");
        int slashes = 0;
        foreach (char c in arg)
        {
            if (c == '\\') { slashes++; continue; }
            if (c == '"')
            {
                sb.Append('\\', slashes * 2 + 1);
                sb.Append('"');
            }
            else
            {
                sb.Append('\\', slashes);
                sb.Append(c);
            }
            slashes = 0;
        }
        sb.Append('\\', slashes * 2);
        sb.Append('"');
        return sb.ToString();
    }

    static string DefaultPeer
    {
        get
        {
            using var s = Registry.CurrentUser.OpenSubKey(Data);
            var key = s?.GetValue("defaultPeer") as string;
            // IP-only defaults cannot be safely associated with a node.
            return key != null && key.Contains(':') ? key : "";
        }
        set
        {
            using var s = Settings;
            if (value == "") s.DeleteValue("defaultPeer", false);
            else s.SetValue("defaultPeer", value, RegistryValueKind.String);
        }
    }

    internal static string InvalidText => T("文本为空、包含不支持的字符，或超过 256 KiB。",
        "The text is empty, contains unsupported characters, or exceeds 256 KiB.");
    internal static string InvalidFiles => T("文件不存在或无法读取，请重试。", "A file is missing or unreadable. Try again.");
    static string SendError(DropPayload payload) => payload.IsFiles
        ? T("发送失败，请检查文件和 Taildrop 后重试。", "Send failed. Check the files and Taildrop, then retry.")
        : T("发送失败，请检查 Taildrop 和手机接收服务后重试。", "Send failed. Check Taildrop and the phone receiver, then retry.");

    // Resolve both manual and saved choices against a fresh status snapshot.
    // Only an unavailable destination allows fallback. Never retry a partial send.
    static bool TrySend(DropPayload payload, string key)
    {
        var network = Status();
        var peer = network.Resolve(key);
        if (peer == null) return false;
        if (payload.Files is { } files)
        {
            int sent = 0;
            foreach (var batch in Batches(files))
            {
                try
                {
                    // Never redirect remaining files to a replacement device.
                    if (sent > 0) peer = Status().Resolve(key) ?? throw new IOException();
                    var args = new[] { "file", "cp", "--update-interval", "0" }.Concat(batch).Append(peer.Ip + ":");
                    Call(null, 3600000, args.ToArray());
                    sent += batch.Length;
                }
                catch (Exception) { throw new BatchFailure(sent, files.Length); }
            }
        }
        else SendText(peer.Ip, network.Self.Ip, payload.Text!);
        return true;
    }

    internal static bool Deliver(DropPayload payload)
    {
        try
        {
            if (payload.Files is { } files)
            {
                foreach (string path in files)
                {
                    if (Directory.Exists(path))
                    {
                        ShowMessage(T("Taildrop 暂不支持发送文件夹，请先打包。", "Archive folders before sending with Taildrop."));
                        return false;
                    }
                    if (!File.Exists(path)) { ShowMessage(InvalidFiles, true); return false; }
                }
            }

            string key = DefaultPeer;
            if (key == "" || !TrySend(payload, key)) LaunchPicker(payload);
            return true;
        }
        catch (Exception ex)
        {
            ShowMessage(ex is BatchFailure ? ex.Message : SendError(payload), true);
            return false;
        }
    }

    // Keep the picker independent of Explorer and the receiver. Only the child
    // inherits the pipe. No clipboard content or paths on disk or in arguments.
    static void LaunchPicker(DropPayload payload)
    {
        var info = new ProcessStartInfo(Exe, "--pick") {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true };
        using var picker = Process.Start(info)!;
        using var input = picker.StandardInput.BaseStream;
        payload.WriteTo(input);
    }

    static void Choose(DropPayload payload)
    {
        Network network;
        try
        {
            network = Status();
            if (network.Self.Ip == "") throw new InvalidDataException();
        }
        catch (Exception)
        {
            ShowMessage(T("无法读取设备列表，请检查 Tailscale。", "Could not load devices. Check Tailscale."), true);
            Environment.ExitCode = 1;
            return;
        }
        string pc = network.Self.Ip;
        using var f = new Form { Text = Name + " — " + pc, ClientSize = new(490, 325),
            StartPosition = FormStartPosition.CenterScreen, FormBorderStyle = FormBorderStyle.FixedDialog,
            MaximizeBox = false, ShowInTaskbar = true };
        // Only come to the front when shown; afterwards the picker is an
        // ordinary window and other applications may cover it.
        f.Shown += (_, _) =>
        {
            try
            {
                ForceForeground(f.Handle);
                f.Activate();
                f.BringToFront();
            }
            catch (Exception) { }
        };
        var list = new ListBox { Left = 12, Top = 42, Width = 466, Height = 220 };
        var peers = network.Phones.ToArray();
        foreach (var peer in peers) list.Items.Add(peer.Display);
        var hint = new Label { Left = 12, Top = 13, Width = 466, Text = peers.Length == 0 ?
            T("未发现同一账号下的在线 Android 手机", "No Android phones online on this account") :
            payload.IsFiles ? T($"选择接收 {payload.Files!.Length} 个文件的手机", $"Choose a phone to receive {payload.Files!.Length} file(s)") :
            T("选择要接收剪贴板文本的手机", "Choose a phone to receive the clipboard text") };
        var send = new Button { Text = T("发送", "Send"), Left = 340, Top = 270,
            Width = 138, Height = 36, Enabled = false };
        list.SelectedIndexChanged += (_, _) => send.Enabled = list.SelectedIndex >= 0;
        bool busy = false;
        f.FormClosing += (_, e) => e.Cancel = busy && e.CloseReason == CloseReason.UserClosing;
        send.Click += async (_, _) => {
            string key = peers[list.SelectedIndex].Key;
            busy = true;
            list.Enabled = send.Enabled = false;
            hint.Text = T("正在发送…", "Sending…");
            try
            {
                if (await Task.Run(() => TrySend(payload, key)))
                {
                    busy = false;
                    f.Close();
                    return;
                }
                hint.Text = T("设备已离线或不可用，请重新选择。", "Phone is offline or unavailable. Choose another.");
            }
            catch (BatchFailure ex)
            {
                busy = false;
                ShowMessage(ex.Message, true);
                f.Close();
                return;
            }
            catch (Exception) { hint.Text = SendError(payload); }
            busy = false;
            list.Enabled = true;
            send.Enabled = list.SelectedIndex >= 0;
        };
        f.Controls.AddRange([hint, list, send]);
        f.ShowDialog();
    }

    // Allow room for the executable, flags, destination and terminating NUL.
    internal static IEnumerable<string[]> Batches(string[] files)
    {
        const int budget = 30000;
        var batch = new List<string>();
        int used = 0;
        foreach (string path in files)
        {
            int size = Quote(path).Length + 1;
            if (size > budget) throw new PathTooLongException();
            if (used + size > budget)
            {
                yield return batch.ToArray();
                batch.Clear();
                used = 0;
            }
            batch.Add(path);
            used += size;
        }
        if (batch.Count > 0) yield return batch.ToArray();
    }

    sealed class BatchFailure(int sent, int total) : IOException(
        T($"已完成 {sent}/{total} 个文件。当前批次可能部分送达，请核对后再发送。",
          $"Completed {sent}/{total} files. Check the last batch before retrying."));
}
