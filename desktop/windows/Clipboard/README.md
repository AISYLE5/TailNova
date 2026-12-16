# TailBridge 剪贴板互联

[中文使用说明](#安装与使用) · [English](#english)

## 安装与使用

1. 手机和电脑使用同一 Tailscale 账号下的个人设备，启用 Taildrop，确认两端能互相发送普通文件。**两端请同时更新**。旧版手动配对记录不再参与收发。
2. Android 主用户首次安装请刷入完整模块，重启并打开 TailBridge，授予 Root 和通知权限。如果已装有支持剪贴板广播的模块，更新同签名 APK 即可。
3. Windows x64 保留官方 Tailscale 客户端，将单文件程序 `TailBridge.Clipboard.exe` 放在固定位置，打开并点“安装插件”。需要 .NET Framework 4.8 或 4.8.1。插件会在当前用户登录时启动后台接收器。更新后请确保旧接收进程已退出，可通过注销并重新登录 Windows 切换版本。请勿同时开启旧的文件拉取任务。
4. **手机发到电脑**。在“发送”页勾选在线电脑，滚动到“剪贴板”，点“粘贴”填入系统剪贴板文本，也可直接输入或编辑，然后点“发送文本”。粘贴会替换输入框中的文本，不会自动发送。
5. **电脑发到手机**。先复制文本，右击桌面或文件夹空白处，选择“通过 TailBridge 发送剪贴板”，再选在线 Android 手机。Windows 11 可能需要点“显示更多选项”。发送成功后选设备窗口会直接关闭。

**卸载**：在 Windows 管理窗口点“卸载插件”，移除当前用户的启动项及本地设置，并停止后台接收器。

## 使用边界与排查

- Windows 不会持续读取剪贴板；只有用户通过右键菜单明确发送时才读取一次。选手机窗口用于指定接收端，不显示发送完成弹窗或接收通知。手机发送限非空 UTF-8 纯文本，最多 256 KiB，保留换行，不支持 NUL。通过验证的手机来信会静默覆盖 Windows 剪贴板。
- 发送时保持两端解锁并自动校时。验证响应等待 30 秒，消息最多有效两分钟。发送成功表示 Taildrop 已接受密文。若 Android 后台冻结应用、锁屏或传输期间接收器停止，可能需要重新发送。
- 如果只有手机前台能收到，请检查 Root、后台运行、剪贴板写入和自启动权限。小米系统可为 TailBridge 开启自启动，将省电策略设为“无限制”，再打开应用。系统仍可能在长时间闲置后冻结进程。
- Windows 接收器监听当前用户下载目录并每五秒补扫。它只处理符合协议的文件，不读取其他文件或剪贴板内容。已处理的文件移入 `D:\DELETE`，没有该目录则移入 `%LOCALAPPDATA%\TailBridge\Consumed`。超时或无效文件可能留在下载目录中。

## 自动验证

每次发送使用三次 Taildrop 传输，不新增监听端口。

1. 发送端生成一次性 RSA-2048 密钥对，发送带随机请求编号和公钥模数的 ASK。
2. 接收端检查设备与目标地址，生成独立的数据编号和 32 字节随机密钥，用 RSA-OAEP（SHA-256、MGF1-SHA-256）加密后，向发送端回传 KEY。Windows 接收器还核对设备归属和系统类型。
3. 发送端解密后，用 AES-256-GCM 加密正文。接收端只接受自己发起验证的数据编号，核对双方地址、时间和认证标签，成功写入剪贴板后作废密钥。私钥不保存在传输文件中。

这套检查依赖 Taildrop 将响应送达指定设备。旧版的逐台授权已取消，请确保账号下的个人设备可信。能控制任一端或读取其应用内存的程序仍可能获取内容。

### 发布与测试

在仓库根目录使用 .NET 10 SDK、JDK 17 及 PowerShell 7 执行以下命令。Android 沿用项目原有构建流程。

```powershell
dotnet build desktop/windows/Clipboard -p:DebugType=None -c Release --artifacts-path build/clipboard -o build/winclip
New-Item -ItemType Directory -Force dist | Out-Null
Copy-Item build/winclip/TailBridge.Clipboard.exe dist/
./tests/clipboard/test.ps1
sh tests/clipboard/receive.sh
```

运行程序的 `--check` 参数可自检 Tailscale 和下载目录，退出码 0 表示通过。自检不读写剪贴板。`--install`、`--uninstall`、`--receive` 和右键菜单调用的 `--send` 由管理窗口及后台扩展使用。

## English

Use both updated clients on personal devices belonging to the same Tailscale account. Enable Taildrop in both directions. Install the Android module and grant TailBridge root and notification access. On Windows x64, keep the executable in a permanent location and choose **Install plugin**. Requires .NET Framework 4.8 or 4.8.1. The helper's main window only installs or removes the plugin. The desktop context menu sends clipboard text to a selected phone; it shows the necessary device picker but no completion dialog. Incoming text is applied silently without a notification.

On Android, select an online PC, tap **Paste** or enter text, then tap **Send text**. On Windows, copy text, right-click the desktop or a folder background and choose **Send clipboard via TailBridge**, then select a phone. No pairing code is required. Incoming text replaces the Windows clipboard silently. Windows reads its clipboard only for an explicit send. Trust all personal devices on your account.

Keep the phone unlocked and clocks synchronized. The challenge times out after 30 seconds. Text is limited to 256 KiB and expires after two minutes. If Android blocks background delivery, enable auto-start and unrestricted battery use for TailBridge. Windows archives processed files in the recovery directory described above.
