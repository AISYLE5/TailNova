// SPDX-License-Identifier: BSD-3-Clause
using Microsoft.Win32;
using System.Diagnostics;
using System.Security.Cryptography;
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
                    byte[] probe = Wire.RandomBytes(32);
                    var wrapped = ProtectedData.Protect(probe, null, DataProtectionScope.CurrentUser);
                    if (!probe.SequenceEqual(ProtectedData.Unprotect(wrapped, null, DataProtectionScope.CurrentUser)))
                        throw new CryptographicException();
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
                case "--pair": Choose(null); break;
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
                "操作失败。请检查 Tailscale 登录状态、设备配对及剪贴板内容（纯文本，最多 256 KiB）。",
                "Check Tailscale, pairing and clipboard contents (plain text, up to 256 KiB)."), Name);
        }
    }

    static void Menu()
    {
        using var f = new Form { Text = Name, ClientSize = new(350, 212), StartPosition = FormStartPosition.CenterScreen };
        var panel = new FlowLayoutPanel { Dock = DockStyle.Fill, Padding = new(12) };
        foreach (var (label, mode) in new[] {
            (T("安装并启动接收", "Install and start"), "--install"),
            (T("配对管理", "Manage pairing"), "--pair"),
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
        MessageBox.Show(T("已注册当前用户登录启动。请保留此程序的位置，并在配对管理中选择手机。",
            "Registered for this user. Keep this executable here and pair a phone."), Name);
    }

    static void Uninstall()
    {
        if (MessageBox.Show(T("移除菜单、启动项及所有配对？", "Remove menus, startup and pairing keys?"),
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

    internal static byte[] Key(string phone, string pc)
    {
        using var settings = Settings;
        byte[] sealedKey = settings.GetValue(phone) as byte[] ?? throw new InvalidDataException();
        return ProtectedData.Unprotect(sealedKey, Encoding.ASCII.GetBytes(phone + "|" + pc),
            DataProtectionScope.CurrentUser);
    }

    static void Choose(string? text)
    {
        var network = Status();
        string pc = network.Self.Ip;
        if (pc == "") throw new InvalidDataException();
        using var settings = Settings;
        using var f = new Form { Text = Name + " — " + pc, ClientSize = new(490, 325),
            StartPosition = FormStartPosition.CenterScreen, FormBorderStyle = FormBorderStyle.FixedDialog };
        var list = new ListBox { Left = 12, Top = 42, Width = 466, Height = 220 };
        var peers = new List<string>();
        foreach (var peer in (network.Peer ?? new()).Values)
        {
            string ip = peer.Ip;
            if (ip.Length == 0) continue;
            bool online = peer.Online;
            bool paired = settings.GetValue(ip) != null;
            if (!online && (text != null || !paired)) continue;
            if (text != null && !paired) continue;
            peers.Add(ip);
            list.Items.Add($"{peer.HostName}   {ip}" + (paired ? "   ✓" : "") + (online ? "" : T(" 离线", " Offline")));
        }
        var hint = new Label { Left = 12, Top = 13, Width = 466, Text = text == null ?
            T("选择在线手机生成新密钥。重新配对会替换旧密钥。", "Choose a phone to create or replace its key.") :
            T("选择已配对的在线手机", "Choose a paired online phone") };
        var ok = new Button { Text = text == null ? T("生成密钥", "Pair") : T("发送", "Send"),
            DialogResult = DialogResult.OK, Left = 340, Top = 270, Width = 138, Height = 36, Enabled = false };
        var forget = new Button { Text = T("取消配对", "Unpair"), Left = 12, Top = 270, Width = 138,
            Height = 36, DialogResult = DialogResult.No, Visible = text == null, Enabled = false };
        list.SelectedIndexChanged += (_, _) => ok.Enabled = forget.Enabled = list.SelectedIndex >= 0;
        f.Controls.AddRange([hint, list, ok, forget]);
        var result = f.ShowDialog();
        if (list.SelectedIndex < 0 || result == DialogResult.Cancel) return;
        string phone = peers[list.SelectedIndex];
        if (result == DialogResult.No) { settings.DeleteValue(phone, false); return; }
        if (text == null)
        {
            byte[] key = Wire.RandomBytes(32);
            string code = Convert.ToBase64String(key).TrimEnd('=').Replace('+', '-').Replace('/', '_');
            using var dialog = new Form { Text = Name, ClientSize = new(530, 158), StartPosition = FormStartPosition.CenterScreen };
            dialog.Controls.Add(new Label { Left = 14, Top = 12, Width = 500, Height = 44,
                Text = T($"在手机 {phone} 上选择 {pc} 并输入下方密钥。配对后双方可以自动覆盖剪贴板。请勿分享密钥。",
                    $"Select {pc} on {phone}. Enter this secret to allow clipboard replacement both ways. Keep private.") });
            dialog.Controls.Add(new TextBox { Left = 14, Top = 60, Width = 500, ReadOnly = true,
                Text = code, Font = new Font(FontFamily.GenericMonospace, 12) });
            dialog.Controls.Add(new Button { Text = T("确认配对", "Confirm"), Left = 370, Top = 104,
                Width = 144, Height = 38, DialogResult = DialogResult.OK });
            if (dialog.ShowDialog() == DialogResult.OK)
                settings.SetValue(phone, ProtectedData.Protect(key, Encoding.ASCII.GetBytes(phone + "|" + pc),
                    DataProtectionScope.CurrentUser));
            return;
        }
        string data = Wire.Seal(Key(phone, pc), pc, phone, text, out var id);
        Call(data, "file", "cp", "--name", $"TBCLIP2-{id}.tbclip", "-", phone + ":");
        MessageBox.Show(T("已通过 Taildrop 发送。", "Sent via Taildrop."), Name);
    }

    internal static long Last
    {
        get { using var s = Settings; return (long)(s.GetValue("last") ?? 0L); }
        set { using var s = Settings; s.SetValue("last", value, RegistryValueKind.QWord); }
    }
}
