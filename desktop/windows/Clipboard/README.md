# TailBridge 剪贴板互联

[中文使用说明](#安装与使用) · [English](#english)

## 安装与使用

1. 手机和电脑使用同一 Tailscale 账号下的个人设备，启用 Taildrop，确认两端能互相发送普通文件。**两端请同时更新**。旧版手动配对记录不再参与收发。
2. Android 主用户首次安装请刷入完整模块，重启并打开 TailBridge，授予 Root 和通知权限。如果已装有支持剪贴板广播的模块，更新同签名 APK 即可。
3. Windows x64 保留官方 Tailscale 客户端，将单文件程序 `TailBridge.exe` 放在固定位置，打开并点“安装插件”。需要 .NET Framework 4.8 或 4.8.1。插件会在当前用户登录时启动后台接收器。更新后请确保旧接收进程已退出，可通过注销并重新登录 Windows 切换版本。请勿同时开启旧的文件拉取任务。
4. **手机发到电脑**。在“发送”页勾选在线电脑，滚动到“剪贴板”，点“粘贴”填入系统剪贴板文本，也可直接输入或编辑，然后点“发送文本”。粘贴会替换输入框中的文本，不会自动发送。Android 按节点 ID 保存选择，升级后请重新勾选设备，旧版按名称保存的选择不会自动沿用。
5. **电脑发到手机**。先复制文本，右击桌面或文件夹空白处，选择“通过 TailBridge 发送剪贴板”，再选在线 Android 手机。Windows 11 可能需要点“显示更多选项”。发送成功后选设备窗口会直接关闭。
6. **拖到 Tailscale 托盘图标发送**。后台接收器运行时，直接拖动**文件**（一次可拖多个）或选中的**文本**，松手落到右下角官方的 Tailscale 托盘图标上，再在设备选择窗口中点“发送”。拖入时，只有 Tailscale 图标槽位内会显示蓝框和“发送”字样。在图标外松手不会发送。文件通过 `tailscale file cp` 发送到所选手机，文件夹请先自行打包为 ZIP；文本沿用下方的加密剪贴板协议。拖到溢出菜单 `^` 里展开的 Tailscale 图标也可以。
7. **默认发送设备**。在管理窗口的“默认发送设备”中选择在线 Android 手机，设置会立即保存。“刷新”可重新加载设备列表。此后拖放和右键发送会直接发往该手机。默认设备离线或已切换账号时会弹出设备选择窗口，传输失败时会显示错误。选择“每次询问（不设默认设备）”可恢复每次选择。

**卸载**：在 Windows 管理窗口点“卸载插件”，移除当前用户的启动项及本地设置，并停止后台接收器。

## 使用边界与排查

- 仅右键发送时读取一次 Windows 剪贴板。拖放直接读取拖入的文件路径或选中文本。选手机窗口用于指定接收端，不显示发送完成弹窗或接收通知。手机发送限非空 UTF-8 纯文本，最多 256 KiB，保留换行，不支持 NUL。通过验证的手机来信会静默覆盖 Windows 剪贴板。
- 设备选择窗口由独立进程显示，打开时切到前台，随后可被其他窗口覆盖。发送内容通过标准输入管道传给选择窗口，不会写入临时文件或选择窗口的命令行参数。
- 默认设备按 Tailscale 账号 ID 和设备 ID 保存到当前用户注册表的 `Software\TailBridge\Clipboard2` 中。发送前会重新查询设备地址。若旧版只保存了 IP，升级后会恢复“每次询问”，请重新选择默认设备。
- 拖放发送是对官方 Tailscale 托盘图标的扩展，并非官方功能：插件在鼠标拖动开始时查找 Tailscale 图标的位置，在图标上覆盖一个几乎透明的 OLE 拖放目标。它不修改、注入或替换官方客户端，因此托盘图标位于自动隐藏任务栏、溢出菜单被收起、Explorer 重启、显示器或 DPI 变化时可能无法定位，此时重试或先把图标固定到任务栏可见区域。后台接收器定时检查鼠标左键状态，按下时通过光标位移识别拖拽。松手时重新查询可见图标并核对最终落点。图标移动、消失或匹配到多个图标时取消发送。文件检查和传输在后台执行。文件仅在用户松手后传给 `tailscale file cp`，并核对目标是本账号在线的 Android 手机。大量文件会按命令行长度分批发送，某一批失败时停止，请核对已收到的文件后再重试。Taildrop 不支持文件夹。
- 发送时保持两端解锁并自动校时。验证响应等待 30 秒，消息最多有效两分钟。两端分别按发送设备判断消息顺序。Android 每次广播中的 Root 操作共用 7 秒预算，超时由模块重试。发送成功表示 Taildrop 已接受密文。若 Android 后台冻结应用、锁屏或传输期间接收器停止，可能需要重新发送。
- 如果只有手机前台能收到，请检查 Root、后台运行、剪贴板写入和自启动权限。小米系统可为 TailBridge 开启自启动，将省电策略设为“无限制”，再打开应用。系统仍可能在长时间闲置后冻结进程。
- Windows 接收器监听当前用户下载目录并每五秒补扫。它只处理符合协议的文件，不读取其他文件或剪贴板内容。已处理的文件移入 `D:\DELETE`，没有该目录则移入 `%LOCALAPPDATA%\TailBridge\Consumed`。超时或无效文件可能留在下载目录中。

## 自动验证

每次发送剪贴板文本使用三次 Taildrop 传输，不新增监听端口。普通文件由 Taildrop 直接传输。

1. 发送端生成一次性 RSA-2048 密钥对，发送带随机请求编号和公钥模数的 ASK。
2. 接收端检查设备与目标地址，生成独立的数据编号和 32 字节随机密钥，用 RSA-OAEP（SHA-256、MGF1-SHA-256）加密后，向发送端回传 KEY。Windows 接收器还核对设备归属和系统类型。
3. 发送端解密后，用 AES-256-GCM 加密正文。接收端只接受自己发起验证的数据编号，核对双方地址、时间和认证标签，成功写入剪贴板后作废密钥。私钥不保存在传输文件中。

这套检查依赖 Taildrop 将响应送达指定设备。旧版的逐台授权已取消，请确保账号下的个人设备可信。能控制任一端或读取其应用内存的程序仍可能获取内容。

### 发布与测试

在仓库根目录使用 .NET 10 SDK、JDK 17 及 PowerShell 7 执行以下命令。Android 沿用项目原有构建流程。

```powershell
dotnet build desktop/windows/Clipboard -p:DebugType=None -c Release --artifacts-path build/clipboard -o build/winclip
New-Item -ItemType Directory -Force dist | Out-Null
Copy-Item build/winclip/TailBridge.exe dist/
./tests/clipboard/test.ps1
sh tests/clipboard/receive.sh
```

运行程序的 `--check` 参数可自检 Tailscale 和下载目录，退出码 0 表示通过。自检不读写剪贴板。`--install`、`--uninstall`、`--receive` 和右键菜单调用的 `--send` 由管理窗口及后台扩展使用。`--sendfiles <文件...>` 与拖放文件使用相同的默认设备和选择窗口。

拖放目标使用 `UIAutomationClient`，因此工程额外引用了 `UIAutomationClient`、`UIAutomationTypes` 和 `WindowsBase`；这些程序集随 .NET Framework 4.8 提供，不需要新增运行时依赖。

## English

Use both updated clients on personal devices belonging to the same Tailscale account. Enable Taildrop in both directions. Install the Android module and grant TailBridge root and notification access. On Windows x64, keep the executable in a permanent location and choose **Install plugin**. Requires .NET Framework 4.8 or 4.8.1. Install or remove the plugin in the helper window. Use the desktop context menu to send clipboard text to a phone. Incoming text is applied silently without a notification.

On Android, select an online PC, tap **Paste** or enter text, then tap **Send text**. On Windows, copy text, right-click the desktop or a folder background and choose **Send clipboard via TailBridge**, then select a phone. After upgrading, reselect Android send targets once. Saved selections now use stable node IDs. No pairing code is required. Incoming text replaces the Windows clipboard silently. Windows reads its clipboard only for a context-menu send. Drag-and-drop uses the supplied selection. The picker receives text and paths through a pipe without creating a temporary file. Trust all personal devices on your account.

Choose a phone under **Default send device** to skip the picker for drag-and-drop and context-menu sends. The helper checks the account and device IDs and looks up the current address before sending. If the phone is offline or the saved setting only contains an IP address, the picker opens. Reselect your phone after upgrading from an IP-only setting. Choose **Ask every time** to clear the default.

TailBridge places an almost transparent drop target over the official Tailscale tray icon during a drag. Drop files or text on the Tailscale icon in the system tray, then pick a phone and press **Send**. Files go through `tailscale file cp`; folders are not supported. The overlay depends on UIAutomation locating the official icon, so it can miss auto-hidden taskbars, a collapsed overflow flyout, Explorer restarts, or a display/DPI change. If the icon moves or disappears during a drag, the drop is cancelled. Large selections are split into batches. Check which files arrived before retrying a failed batch. The blue border, **Send** label and drop area stay within the Tailscale icon slot. It never injects into or replaces Tailscale.

Keep the phone unlocked and clocks synchronized. The challenge times out after 30 seconds. Text is limited to 256 KiB and expires after two minutes. If Android blocks background delivery, enable auto-start and unrestricted battery use for TailBridge. Windows archives processed files in the recovery directory described above.
