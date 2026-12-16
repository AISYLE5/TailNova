// SPDX-License-Identifier: BSD-3-Clause
using Microsoft.Win32;
using System.Security.Cryptography;
using System.Diagnostics;
using System.Text;
using System.Runtime.Serialization.Json;
using System.Net;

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
                        using var receiver = new Receiver(stop);
                        Application.Run(receiver);
                    }
                    break;
                case "--install": Install(); break;
                case "--uninstall": Uninstall(); break;
                case "--send":
                    string text = Clipboard.GetText(TextDataFormat.UnicodeText);
                    if (text.Length == 0 || Wire.Utf8.GetByteCount(text) > Wire.Limit || text.Contains('\0'))
                        throw new InvalidDataException();
                    Choose(text);
                    break;
                default: Menu(); break;
            }
        }
        catch (Exception)
        {
            Environment.ExitCode = 1;
            if (mode is not ("--receive" or "--check")) MessageBox.Show(T(
                "操作失败。请检查 Tailscale 登录状态、对端接收程序及剪贴板内容（纯文本，最多 256 KiB）。",
                "Check Tailscale, the receiver and clipboard contents (plain text, up to 256 KiB)."), Name);
        }
    }

    static void Menu()
    {
        using var f = new Form { Text = Name, ClientSize = new(350, 164), StartPosition = FormStartPosition.CenterScreen };
        var panel = new FlowLayoutPanel { Dock = DockStyle.Fill, Padding = new(12) };
        foreach (var (label, mode) in new[] {
            (T("安装并启动接收", "Install and start"), "--install"),
            (T("发送剪贴板", "Send clipboard"), "--send"),
            (T("卸载扩展", "Uninstall"), "--uninstall") })
        {
            var b = new Button { Text = label, Width = 318, Height = 40 };
            b.Click += (_, _) => Process.Start(Exe, mode);
            panel.Controls.Add(b);
        }
        f.Controls.Add(panel);
        f.ShowDialog();
    }

    static void Install()
    {
        // Portable registration: never replace an existing client or scheduled task.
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
        Process.Start(Exe, "--receive");
        MessageBox.Show(T("已注册当前用户登录启动。请保留此程序的位置，现在可以直接收发文本。",
            "Registered for this user. Keep this executable here. You can send and receive text now."), Name);
    }

    static void Uninstall()
    {
        if (MessageBox.Show(T("移除菜单、启动项及本地设置？", "Remove menus, startup and local settings?"),
                Name, MessageBoxButtons.YesNo) != DialogResult.Yes) return;
        using var run = Registry.CurrentUser.OpenSubKey(Run, true);
        run?.DeleteValue(Name, false);
        foreach (var path in Menus) Registry.CurrentUser.DeleteSubKeyTree(path, false);
        if (EventWaitHandle.TryOpenExisting(Stop, out var stop)) { using (stop) stop.Set(); }
        Registry.CurrentUser.DeleteSubKeyTree(Data, false);
        MessageBox.Show(T("扩展已卸载。", "Extension uninstalled."), Name);
    }

    static string Call(string? input, params string[] args)
    {
        var info = new ProcessStartInfo(Cli) {
            RedirectStandardInput = input != null, UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true,
            RedirectStandardError = true, StandardOutputEncoding = Encoding.UTF8
        };
        // Only fixed CLI switches, a generated file name and a canonical IPv4 target.
        info.Arguments = string.Join(" ", args);
        using var proc = Process.Start(info)!;
        var output = proc.StandardOutput.ReadToEndAsync();
        var error = proc.StandardError.ReadToEndAsync();
        async Task Feed()
        {
            if (input == null) return;
            using var stdin = proc.StandardInput.BaseStream;
            byte[] bytes = Encoding.ASCII.GetBytes(input);
            await stdin.WriteAsync(bytes, 0, bytes.Length).ConfigureAwait(false);
        }
        var feed = Feed();
        if (!proc.WaitForExit(30000)) { proc.Kill(); throw new TimeoutException(); }
        feed.GetAwaiter().GetResult();
        if (proc.ExitCode != 0 || error.Result.IndexOf("failed", StringComparison.OrdinalIgnoreCase) >= 0)
            throw new IOException();
        return output.Result;
    }

    [System.Runtime.Serialization.DataContract]
    sealed class Node
    {
        [System.Runtime.Serialization.DataMember] public string[]? TailscaleIPs { get; set; }
        [System.Runtime.Serialization.DataMember] public string? HostName { get; set; }
        [System.Runtime.Serialization.DataMember] public bool Online { get; set; }

        [System.Runtime.Serialization.DataMember] public long UserID { get; set; }
        [System.Runtime.Serialization.DataMember] public string? OS { get; set; }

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
    sealed class Network
    {
        [System.Runtime.Serialization.DataMember] public Node Self { get; set; } = null!;
        [System.Runtime.Serialization.DataMember] public Dictionary<string, Node>? Peer { get; set; }
    }

    static Network Status()
    {
        var serializer = new DataContractJsonSerializer(typeof(Network),
            new DataContractJsonSerializerSettings { UseSimpleDictionaryFormat = true });
        using var input = new MemoryStream(Encoding.UTF8.GetBytes(Call(null, "status", "--json")));
        return (Network)serializer.ReadObject(input)!;
    }

    static bool Eligible(Network network, Node peer) =>
        network.Self.UserID > 0 && network.Self.UserID == peer.UserID && peer.Online &&
        peer.OS == "android" && peer.Ip != "";

    internal static bool OwnPhone(string phone, string pc)
    {
        var network = Status();
        return pc == network.Self.Ip && (network.Peer ?? new()).Values.Any(p =>
            p.Ip == phone && Eligible(network, p));
    }

    internal static void Transfer(string phone, string id, string data) =>
        Call(data, "file", "cp", "--name", $"TBCLIP2-{id}.tbclip", "-", phone + ":");

    internal static void Send(string phone, string pc, string text)
    {
        if (!OwnPhone(phone, pc)) throw new InvalidDataException();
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

    static void Choose(string text)
    {
        var network = Status();
        string pc = network.Self.Ip;
        if (pc == "") throw new InvalidDataException();
        using var f = new Form { Text = Name + " — " + pc, ClientSize = new(490, 325),
            StartPosition = FormStartPosition.CenterScreen, FormBorderStyle = FormBorderStyle.FixedDialog };
        var list = new ListBox { Left = 12, Top = 42, Width = 466, Height = 220 };
        var peers = new List<string>();
        foreach (var peer in (network.Peer ?? new()).Values.Where(p => Eligible(network, p)))
        {
            peers.Add(peer.Ip);
            list.Items.Add($"{peer.HostName}   {peer.Ip}");
        }
        var hint = new Label { Left = 12, Top = 13, Width = 466, Text = peers.Count == 0 ?
            T("未发现同一账号下的在线 Android 手机", "No Android phones online on this account") :
            T("选择已安装 TailBridge 的在线手机", "Choose an online phone running TailBridge") };
        var ok = new Button { Text = T("发送", "Send"), Left = 340, Top = 270, Width = 138, Height = 36, Enabled = false };
        list.SelectedIndexChanged += (_, _) => ok.Enabled = list.SelectedIndex >= 0;
        bool busy = false;
        f.FormClosing += (_, e) => e.Cancel = busy && e.CloseReason == CloseReason.UserClosing;
        ok.Click += async (_, _) => {
            string phone = peers[list.SelectedIndex];
            busy = true;
            list.Enabled = ok.Enabled = false;
            hint.Text = T("正在等待手机验证，请保持手机解锁…", "Waiting for the phone. Keep it unlocked…");
            try
            {
                await Task.Run(() => Send(phone, pc, text));
                MessageBox.Show(f, T("已通过 Taildrop 发送。", "Sent via Taildrop."), Name);
                busy = false;
                f.Close();
            }
            catch (Exception)
            {
                busy = false;
                list.Enabled = ok.Enabled = true;
                hint.Text = T("发送失败，请检查手机接收服务、后台权限和 Taildrop 后重试。",
                    "Check the phone receiver, background access and Taildrop. Retry.");
            }
        };
        f.Controls.AddRange([hint, list, ok]);
        f.ShowDialog();
    }

    internal static long Last
    {
        get { using var s = Settings; return (long)(s.GetValue("last") ?? 0L); }
        set { using var s = Settings; s.SetValue("last", value, RegistryValueKind.QWord); }
    }
}
