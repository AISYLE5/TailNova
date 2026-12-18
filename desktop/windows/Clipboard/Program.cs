// SPDX-License-Identifier: BSD-3-Clause
using Microsoft.Win32;
using UI = DesktopUi;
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
    internal const string Data = @"Software\TailBridge\Clipboard2";
    const string Stop = @"Local\TailBridge.Clipboard2.Stop";
    static readonly string[] LegacyMenus = {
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

    [DllImport("user32.dll")] internal static extern IntPtr GetForegroundWindow();

    // Feedback for background sends comes to the front when it appears, then
    // behaves like a normal window so other applications can cover it.
    internal static void ShowMessage(string text, bool error = false) =>
        NativeMessageBox(IntPtr.Zero, text, "TailBridge", 0x00010000 /* MB_SETFOREGROUND */ |
            (error ? 0x10u /* MB_ICONERROR */ : 0x40u /* MB_ICONINFORMATION */));

    [STAThread]
    static void Main(string[] args)
    {
        string mode = args.FirstOrDefault() ?? "--menu";
        if (mode is "--menu" or "--pick") UI.Initialize();
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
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
                        RemoveLegacyMenus();
                        using var stop = new EventWaitHandle(false, EventResetMode.ManualReset, Stop);
                        using var drop = new TrayDrop(() => stop.WaitOne(0));
                        using var receiver = new Receiver(stop);
                        using var shortcut = new SendShortcut(() => !stop.WaitOne(0) && !receiver.Locked);
                        shortcut.Apply(SendShortcut.Read());
                        Application.Run(receiver);
                    }
                    break;
                case "--install": Install(); break;
                case "--uninstall": Uninstall(); break;
                case "--sendfiles":
                    if (!Deliver(DropPayload.FromFiles(args.Skip(1).ToArray()))) Environment.ExitCode = 1;
                    break;
                case "--pick" when args.Length == 1 && Console.IsInputRedirected:
                    DropPayload payload;
                    using (var input = Console.OpenStandardInput()) payload = DropPayload.ReadFrom(input);
                    using (var picker = CreatePicker(payload)) picker.ShowDialog();
                    break;
                case "--menu": using (var menu = CreateMenu()) menu.ShowDialog(); break;
                default: Environment.ExitCode = 2; break;
            }
        }
        catch (Exception)
        {
            Environment.ExitCode = 1;
            if (mode == "--sendfiles") ShowMessage(InvalidFiles, true);
        }
    }

    internal static Form CreateMenu()
    {
        var f = UI.Window(T("TailBridge 设置", "TailBridge Settings"), 504, 456);
        UI.Brand(f);
        var install = UI.Action(T("安装插件", "Install"), 360, 29, 116, primary: true);
        var repair = UI.Action(T("重新安装", "Reinstall"), 284, 29, 96);
        var uninstall = UI.Action(T("卸载", "Uninstall"), 388, 29, 88, plain: true);
        var status = UI.Label("", 88, 51, 192, 22);
        UI.Heading(f, T("默认发送设备", "Default device"), "\uE8EA", 28, 116);
        var target = UI.DeviceSelector();
        var refresh = UI.Action(T("刷新", "Refresh"), 388, 157, 88);
        var targetHint = UI.Label("", 28, 202, 448, 40);
        targetHint.TextAlign = ContentAlignment.TopLeft;
        var shortcut = new ShortcutOptions { Bounds = UI.Box(28, 260, 448, 132) };
        var footer = new Panel { Bounds = UI.Box(0, 392, 504, 64), BackColor = UI.Surface };
        var tip = UI.Label(T("将文件、文件夹或选中的文本拖到 Tailscale 托盘图标即可发送。",
            "Drop files, folders or selected text on the Tailscale tray icon to send."), 60, 8, 416, 48);
        var symbol = UI.Label("\uE896", 28, 16, 28, 32);
        symbol.Font = UI.Symbol;
        symbol.ForeColor = UI.Accent;
        footer.Controls.AddRange([UI.Rule(0, 0, 504), symbol, tip]);
        void UpdateStatus()
        {
            bool installed = Installed();
            install.Visible = !installed;
            repair.Visible = uninstall.Visible = installed;
            status.Text = installed ? T("插件已安装", "Plugin installed") : T("尚未安装插件", "Plugin not installed");
        }
        void RunAction(Action action)
        {
            try { action(); UpdateStatus(); }
            catch { ShowMessage(T("操作失败，请检查当前用户的注册表权限。", "Operation failed. Check registry permissions."), true); }
        }
        install.Click += InstallClick;
        repair.Click += InstallClick;
        async void InstallClick(object? sender, EventArgs e)
        {
            RunAction(Install);
            await Task.Delay(800);
            if (!f.IsDisposed) shortcut.LoadSetting();
        }
        bool loadFailed = false;
        void UpdateTargetHint()
        {
            if (loadFailed)
            {
                targetHint.Text = T("无法读取 Tailscale 设备列表，请检查 Tailscale 后点“刷新”。",
                    "Could not read the Tailscale device list. Check Tailscale and press Refresh.");
                return;
            }
            targetHint.Text = target.SelectedItem is TargetChoice { Key.Length: > 0 }
                ? T("直接发送到所选手机。手机离线时，可改选其他设备。",
                    "Send directly to this phone. If it is offline, choose another device.")
                : T("每次发送前选择接收手机。", "Choose a phone each time you send.");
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
            target.Items.Add(new TargetChoice("", T("每次询问", "Ask every time")));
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
            shortcut.LoadSetting();
            if (refresh.Enabled) await LoadTargets();
        };
        refresh.Click += async (_, _) => await LoadTargets();
        f.Shown += async (_, _) => await LoadTargets();
        f.Controls.AddRange([status, install, repair, uninstall, target, refresh, targetHint, UI.Rule(28, 240, 448), shortcut, footer]);
        UpdateStatus();
        return f;
    }

    sealed class TargetChoice(string key, string text)
    {
        internal string Key => key;
        internal string Text => text;
        public override string ToString() => Text;
    }

    static void Install()
    {
        using var run = Registry.CurrentUser.CreateSubKey(Run);
        run.SetValue(Name, $"\"{Exe}\" --receive");
        RemoveLegacyMenus();
        StartReceiver();
    }

    static void Uninstall()
    {
        using var run = Registry.CurrentUser.OpenSubKey(Run, true);
        run?.DeleteValue(Name, false);
        RemoveLegacyMenus();
        if (EventWaitHandle.TryOpenExisting(Stop, out var stop)) { using (stop) stop.Set(); }
        Registry.CurrentUser.DeleteSubKeyTree(Data, false);
    }

    static bool Installed()
    {
        using var run = Registry.CurrentUser.OpenSubKey(Run);
        return run?.GetValue(Name) is string;
    }

    static void RemoveLegacyMenus()
    {
        // Clean up older installations without making the receiver depend on shell permissions.
        foreach (var path in LegacyMenus)
        {
            try
            {
                using (var key = Registry.CurrentUser.OpenSubKey(path))
                    if (key == null) continue;
                Registry.CurrentUser.DeleteSubKeyTree(path, false);
            }
            catch (Exception ex) when (ex is UnauthorizedAccessException or IOException or System.Security.SecurityException) { }
        }
    }

    static void StartReceiver() => Process.Start(new ProcessStartInfo(Exe, "--receive") {
        UseShellExecute = true, WindowStyle = ProcessWindowStyle.Hidden
    });

    static string Call(byte[]? input, int timeoutMs, params string[] args) =>
        RunCli(input == null ? null : stream => stream.Write(input, 0, input.Length), timeoutMs, args);

    static string RunCli(Action<Stream>? write, int timeoutMs, params string[] args)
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
        void StopChild()
        {
            try { proc.Kill(); } catch (InvalidOperationException) { /* Already exited. */ }
        }
        void Feed()
        {
            using var stdin = proc.StandardInput.BaseStream;
            try { write?.Invoke(stdin); }
            catch
            {
                // Do not signal a normal EOF for a partially written archive.
                StopChild();
                throw;
            }
        }
        var feed = write == null ? Task.CompletedTask : Task.Run(Feed);
        if (write == null) proc.StandardInput.Close();
        if (!proc.WaitForExit(timeoutMs))
        {
            StopChild();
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
        public override string ToString() => Display;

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

    // Concurrent lookups share only the in-flight CLI process. Never reuse a
    // completed device list for a later send or a subsequent file batch.
    static readonly object statusLock = new();
    static Lazy<Network>? inFlight;
    static Network Status()
    {
        Lazy<Network> request;
        lock (statusLock)
            request = inFlight ??= new Lazy<Network>(() =>
            {
                try { return ParseStatus(Call(null, 30000, "status", "--json")); }
                finally { lock (statusLock) inFlight = null; }
            });
        return request.Value;
    }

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
        Call(Encoding.ASCII.GetBytes(data), 30000, "file", "cp", "--name", $"TBCLIP2-{id}.tbclip", "-", phone + ":");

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
    static string SendError(DropPayload payload) => payload.IsFiles || payload.Png != null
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
            var folders = files.Distinct().Where(Directory.Exists)
                .ToDictionary(path => path, path => new FolderArchive(path));
            int sent = 0;
            foreach (var batch in Batches(files, folders.ContainsKey))
            {
                try
                {
                    // Never redirect remaining files to a replacement device.
                    if (sent > 0 || folders.Count != 0) peer = Status().Resolve(key) ?? throw new IOException();
                    if (folders.TryGetValue(batch[0], out var folder))
                        RunCli(folder.WriteTo, 3600000, "file", "cp", "--update-interval", "0",
                            "--name", folder.Name, "-", peer.Ip + ":");
                    else
                    {
                        var args = new[] { "file", "cp", "--update-interval", "0" }.Concat(batch).Append(peer.Ip + ":");
                        Call(null, 3600000, args.ToArray());
                    }
                    sent += batch.Length;
                }
                catch (Exception) { throw new BatchFailure(sent, files.Length); }
            }
        }
        else if (payload.Png is { } png)
        {
            string name = $"Clipboard-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid().ToString("N").Substring(0, 8)}.png";
            Call(png, 3600000, "file", "cp", "--update-interval", "0", "--name", name, "-", peer.Ip + ":");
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
                    if (!File.Exists(path) && !Directory.Exists(path)) { ShowMessage(InvalidFiles, true); return false; }
                }
            }

            string key = DefaultPeer;
            if (key == "" || !TrySend(payload, key)) LaunchPicker(payload);
            return true;
        }
        catch (Exception ex)
        {
            ShowMessage(ex is BatchFailure or FolderArchive.Unsupported ? ex.Message : SendError(payload), true);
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

    internal static Form CreatePicker(DropPayload payload)
    {
        var f = UI.Window("TailBridge", 472, 440);
        var title = UI.Label(T("发送到手机", "Send to phone"), 28, 18, 320, 40, true);
        title.Font = UI.Title;
        var summary = UI.Label(payload.IsFiles
            ? T($"已选择 {payload.Files!.Length} 项，文件夹将打包为 ZIP", $"{payload.Files!.Length} item(s) · Folders will be zipped")
            : payload.Png != null ? T("剪贴板图片 · PNG", "Clipboard image · PNG") :
                T("剪贴板文本", "Clipboard text"), 28, 58, 416, 24);
        var summaryText = summary.Text;
        var refresh = UI.Action(T("刷新", "Refresh"), 356, 26, 88);
        var list = UI.DeviceList();
        var hint = UI.Label("", 28, 160, 416, 120);
        hint.TextAlign = ContentAlignment.MiddleCenter;
        var cancel = UI.Action(T("取消", "Cancel"), 244, 380, 92);
        var send = UI.Action(T("发送", "Send"), 348, 380, 96, primary: true);
        send.Enabled = false;
        cancel.DialogResult = DialogResult.Cancel;
        f.CancelButton = cancel;
        f.AcceptButton = send;
        bool busy = false;
        async Task LoadPhones()
        {
            summary.Text = summaryText;
            refresh.Enabled = send.Enabled = list.Visible = false;
            list.Items.Clear();
            hint.Visible = true;
            hint.Text = T("正在查找在线手机…", "Looking for phones…");
            try
            {
                var network = await Task.Run(Status);
                if (f.IsDisposed || !f.Visible) return;
                if (network.Self.Ip == "") throw new InvalidDataException();
                f.Text = "TailBridge — " + network.Self.Ip;
                foreach (var peer in network.Phones) list.Items.Add(peer);
                list.Visible = list.Items.Count != 0;
                hint.Visible = !list.Visible;
                hint.Text = T("没有在线的 Android 手机\n请在手机上连接同一账号的 Tailscale，然后刷新。",
                    "No Android phones online\nConnect a phone to the same Tailscale account and refresh.");
                if (list.Visible) list.Focus();
                Environment.ExitCode = 0;
            }
            catch (Exception)
            {
                if (f.IsDisposed || !f.Visible) return;
                hint.Text = T("无法读取设备列表\n请检查 Tailscale 连接，然后刷新。", "Could not load devices\nCheck Tailscale and refresh.");
                Environment.ExitCode = 1;
            }
            finally { if (!f.IsDisposed) refresh.Enabled = true; }
        }
        f.Shown += async (_, _) =>
        {
            try { ForceForeground(f.Handle); f.Activate(); f.BringToFront(); }
            catch (Exception) { }
            await LoadPhones();
        };
        refresh.Click += async (_, _) => await LoadPhones();
        list.SelectedIndexChanged += (_, _) => send.Enabled = !busy && list.SelectedItem is Node;
        f.FormClosing += (_, e) => e.Cancel = busy && e.CloseReason == CloseReason.UserClosing;
        send.Click += async (_, _) =>
        {
            if (busy || list.SelectedItem is not Node peer) return;
            busy = true;
            list.Enabled = send.Enabled = refresh.Enabled = cancel.Enabled = false;
            try
            {
                if (await Task.Run(() => TrySend(payload, peer.Key)))
                {
                    busy = false;
                    f.Close();
                    return;
                }
                summary.Text = T("设备已离线，请刷新后重新选择。", "Phone unavailable. Refresh and try again.");
            }
            catch (BatchFailure ex)
            {
                busy = false;
                ShowMessage(ex.Message, true);
                f.Close();
                return;
            }
            catch (FolderArchive.Unsupported ex) { ShowMessage(ex.Message, true); }
            catch (Exception) { ShowMessage(SendError(payload), true); }
            busy = false;
            list.Enabled = refresh.Enabled = cancel.Enabled = true;
            send.Enabled = list.SelectedIndex >= 0;
        };
        f.Controls.AddRange([title, summary, list, hint, refresh, UI.Rule(28, 94, 416),
            UI.Rule(0, 360, 472), cancel, send]);
        return f;
    }

    // Allow room for the executable, flags, destination and terminating NUL.
    internal static IEnumerable<string[]> Batches(string[] files, Predicate<string>? isFolder = null)
    {
        const int budget = 30000;
        var batch = new List<string>();
        int used = 0;
        foreach (string path in files)
        {
            if (isFolder?.Invoke(path) == true)
            {
                if (batch.Count != 0) yield return batch.ToArray();
                batch.Clear();
                used = 0;
                yield return [path];
                continue;
            }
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
        T($"已完成 {sent}/{total} 项。当前批次可能部分送达，请核对后再发送。",
          $"Completed {sent}/{total} items. Check the last batch before retrying."));
}
