# TailBridge 剪贴板互联

[中文使用说明](#安装和配对) · [English](#english)

## 安装和配对

1. 手机用 Magisk 或 KernelSU 覆盖刷入带剪贴板功能的完整模块，重启并打开 TailBridge，授予 Root 和通知权限。只更新 APK 无法更新后台接收脚本。本版支持 Android 主用户，手机和电脑需登录同一 Tailscale 账号，启用 Taildrop，使用未加标签的个人设备。
2. Windows x64 保留官方 Tailscale，先确认普通文件能送达。将独立版 `TailBridge.Clipboard.exe` 放在固定位置后打开，点“安装并启动接收”。精简版需要 .NET 10 Desktop Runtime，两版任选其一。不要启用旧的 `Install-TailsBridge.ps1 -InstallReceiveWatcher` 拉取任务。
3. 在电脑点“配对管理”，选择在线手机，点“生成密钥”。手机“发送”页仅勾选该电脑，向下滚动到“剪贴板”，点“配对设备”，核对电脑 IP 后输入屏幕上的 43 位密钥。注意区分大小写。手机提示配对成功后，在电脑点“确认配对”。每对设备单独配对。不要截图或把密钥发到聊天中。
4. 手机向电脑发送时，勾选已配对电脑，输入或粘贴多行文本，点“发送文本”。电脑向手机发送时，先复制纯文本，再右击桌面或文件夹空白处，选择“通过 TailBridge 发送剪贴板”，选择已配对的在线手机。Windows 11 可能需先点“显示更多选项”。

**配对即允许对方自动覆盖剪贴板。** 收到通知后直接粘贴。粘贴命令前请核对内容。发送完成只表示 Taildrop 已接受传输，不保证对方已写入剪贴板。系统禁用通知或专注模式可能隐藏提示。

### 使用边界与隐私

- 只在手动发送时读取文本，无剪贴板监听或自动回传。仅支持非空 UTF-8 文本，最多 256 KiB，不支持 NUL。保留空格和多行。系统或其他剪贴板管理器可能自行保存历史。
- 通过 Taildrop 传输 AES-256-GCM 密文。Windows 使用当前用户 DPAPI，Android 使用 Android Keystore。配对绑定双方 Tailscale IPv4，地址或密钥变化后需要重新配对。不要复用密钥。
- 双方需自动校时。仅接受两分钟内且不超过本机时间 15 秒的消息。已成功写入的时间戳用来拒绝旧消息和重复消息。锁屏期间请先解锁再试，过期需重发。没有新增网络端口。
- 官方 Windows 客户端将文件放入下载目录。扩展监听创建和重命名事件，每五秒补扫。只有通过认证的传输文件才会移出下载目录。根据仓库文件保留规则，有 `D:\DELETE` 时将密文移到那里，否则移到 `%LOCALAPPDATA%\TailBridge\Consumed`。密文仍占磁盘空间，扩展不提供历史浏览或正文日志。未通过认证的文件不会写入剪贴板。
- Android 的 Root 模块负责接收并暂存密文，应用通过受权限保护的广播唤醒，在后台解密后调用系统剪贴板 API。被强行停止、Root 授权失效或 ROM 禁止后台写入时可能无法接收。请检查授权并重新打开应用。未配对或密钥不匹配的消息可能以普通加密文件显示。
- 取消配对时，在电脑的配对管理和手机的配对对话框分别点“取消配对”。Windows 点“卸载扩展”可移除当前用户的菜单、登录启动项和配对，停止当前会话的接收器。不会卸载官方客户端、移除便携程序或清理之前移出的密文。

### 发布与测试

在仓库根目录使用 .NET 10 SDK、JDK 17 及 PowerShell 7 执行以下命令。Android 沿用项目原有构建流程。

```powershell
dotnet publish desktop/windows/Clipboard -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:EnableCompressionInSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:DebugType=None --artifacts-path build/artifacts -o build/winclip
./tests/clipboard/test.ps1
sh tests/clipboard/receive.sh
```

运行程序的 `--check` 参数可自检 Tailscale、下载目录及 DPAPI，退出码 0 表示通过。自检不读写剪贴板。另支持 `--install`、`--pair`、`--send`、`--receive` 和 `--uninstall`。

跨端协议使用无换行 ASCII 消息 `TBCLIP2|id|time|from|to|body`。id 为 32 位小写十六进制 UUID，time 为 Unix 毫秒，from 和 to 为配对时的 IPv4。前五项连同尾部分隔符为 AAD，body 为 12 字节随机 IV、UTF-8 密文和 16 字节认证标签拼接后做标准 Base64。文件名为 `TBCLIP2-<id>.tbclip`，配对密钥为 32 字节随机数的无填充 Base64URL。

### 真机验收

- 手机退出到后台，双向发送带中文、Emoji 和空行的文本，检查通知与粘贴结果。发送普通文件时应仅触发文件通知。
- 连续发送、重启后登录、锁屏超过两分钟再解锁，检查无重复覆盖或过期覆盖。撤销配对后不得再自动写入。
- 卸载扩展后检查菜单和接收进程已退出，官方 Taildrop 仍能正常接收普通文件。

## English

Keep the Windows x64 executable in a permanent location and choose **Install and start**. Use the standalone build or install the .NET 10 Desktop Runtime for the smaller build. Keep the official Tailscale client running. Install the matching full Android module and grant TailBridge root and notification permissions.

Choose **Manage pairing** on Windows, select the phone and generate a key. Select only that PC on the Android Send screen, open **Pair device**, enter the private key, then confirm on Windows. Pairing lets the peer replace your clipboard automatically. Use **Send text** on Android or **Send clipboard via TailBridge** on the desktop or folder background. Send only plain UTF-8 text up to 256 KiB. Keep clocks synchronized. Messages expire after two minutes.

Encrypted delivery files are moved out of Downloads to `D:\DELETE` if present, otherwise to `%LOCALAPPDATA%\TailBridge\Consumed`. Uninstall removes only this user's registration and pairing keys, leaving the portable executable, recovered ciphertext and official client intact.
