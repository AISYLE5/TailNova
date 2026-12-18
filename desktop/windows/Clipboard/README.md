# TailBridge 剪贴板互联

[中文使用说明](#安装与使用) · [English](#english)

## 安装与使用

1. 手机和电脑使用同一 Tailscale 账号下的个人设备，启用 Taildrop，确认两端能互相发送普通文件。**两端请同时更新**。旧版手动配对记录不再参与收发。
2. Android 主用户首次安装请刷入完整模块，重启并打开 TailBridge，授予 Root 和通知权限。如果已装有支持剪贴板广播的模块，更新同签名 APK 即可。
3. Windows x64 保留官方 Tailscale 客户端，将单文件程序 `TailBridge.exe` 放在固定位置，打开并点“安装插件”。需要 .NET Framework 4.8 或 4.8.1。插件会在当前用户登录时启动后台接收器。更新后请确保旧接收进程已退出，可通过注销并重新登录 Windows 切换版本。请勿同时开启旧的文件拉取任务。
4. **手机发到电脑**。在“发送”页勾选在线电脑，滚动到“剪贴板”，点“粘贴”填入系统剪贴板文本，也可直接输入或编辑，然后点“发送文本”。粘贴会替换输入框中的文本，不会自动发送。Android 按节点 ID 保存选择，升级后请重新勾选设备，旧版按名称保存的选择不会自动沿用。
5. **电脑发到手机**。先复制文本、图片、文件或文件夹，按全局快捷键（默认 `Ctrl+Shift+C`），再选在线 Android 手机。发送成功后选设备窗口会直接关闭。
6. **拖到 Tailscale 托盘图标发送**。后台接收器运行时，直接拖动**文件、文件夹**（可混选多个）或选中的**文本**，松手落到右下角官方的 Tailscale 托盘图标上，在设备选择窗口中选中手机后点“发送”或按 Enter，按 Esc 可取消。若没有在线手机，可在连接后点“刷新”。拖入时，只有 Tailscale 图标槽位内会显示蓝框和“发送”字样。在图标外松手不会发送。文件通过 `tailscale file cp` 发送到所选手机，每个文件夹自动打包为独立 ZIP；文本沿用下方的加密剪贴板协议。拖到溢出菜单 `^` 里展开的 Tailscale 图标也可以。
7. **默认发送设备**。在管理窗口的“默认发送设备”中选择在线 Android 手机，设置会立即保存。“刷新”可重新加载设备列表。此后拖放和快捷键发送会直接发往该手机。默认设备离线或已切换账号时会弹出设备选择窗口，传输失败时会显示错误。选择“每次询问”可清除默认设备。
8. **全局快捷键**。后台接收器运行时，按 `Ctrl+Shift+C` 发送当前剪贴板中的文本、图片、文件或文件夹。可直接发送截图。若设置了在线默认设备，按键将直接发送。点击管理窗口中的快捷键输入框，按住 Ctrl 或 Alt（可同时按住，也可加 Shift），再按字母、数字或 F1–F11。按 Enter 或点击“保存”立即生效，按 Esc 取消修改。点“停用”关闭快捷键，点“默认”恢复默认组合。若注册失败请换一个组合。全局快捷键可能覆盖终端等应用中的同名快捷键。

**卸载**：在 Windows 管理窗口点“卸载插件”，移除当前用户的启动项及本地设置，并停止后台接收器。

## 使用边界与排查

- 同时存在多种格式时，优先发送文件和文件夹，其次是图片，最后是文本。在资源管理器复制图片文件会发送原文件，截图或复制图片内容则通过内存管道发送 PNG（最大 64 MiB）。图片和文件由手机的 Taildrop 接收，不会写入手机剪贴板。
- 每个文件夹以“文件夹名.zip”发送，保留顶层目录、子目录、空目录和隐藏文件。混选时普通文件独立发送。选定设备后才开始打包，直接写入 Tailscale 管道，无临时 ZIP。请提前检查目录内容，传输期间不要修改源文件。不支持驱动器根目录、共享根目录，或包含符号链接、目录联接等重解析点的文件夹。
- 仅在快捷键发送时读取一次 Windows 剪贴板。拖放直接读取拖入的文件、文件夹路径或选中文本。选手机窗口用于指定接收端，不显示发送完成弹窗或接收通知。手机发送限非空 UTF-8 纯文本，最多 256 KiB，保留换行，不支持 NUL。通过验证的手机来信会静默覆盖 Windows 剪贴板。
- 设备选择窗口由独立进程显示，打开时切到前台，随后可被其他窗口覆盖。发送内容通过标准输入管道传给选择窗口，不会写入临时文件或选择窗口的命令行参数。
- 默认设备按 Tailscale 账号 ID 和设备 ID 保存到当前用户注册表的 `Software\TailBridge\Clipboard2` 中。发送前会重新查询设备地址。若旧版只保存了 IP，升级后会恢复“每次询问”，请重新选择默认设备。
- 拖放发送是对官方 Tailscale 托盘图标的扩展，并非官方功能：插件在拖动接近任务栏或溢出菜单时批量读取图标属性，查找 Tailscale 图标的位置，在图标上覆盖一个几乎透明的 OLE 拖放目标。它不修改、注入或替换官方客户端，因此托盘图标位于自动隐藏任务栏、溢出菜单被收起、Explorer 重启、显示器或 DPI 变化时可能无法定位，此时重试或先把图标固定到任务栏可见区域。后台接收器监听系统拖动开始事件，也通过鼠标左键状态和光标位移识别拖拽。未找到图标时每 250 毫秒重试，找到后在本次拖动中最多复用位置 500 毫秒。后台接收器每 5 秒检查一次拖放线程，异常退出时重新启动。拖入目标后暂停更新位置，检测到松手后最多等待 250 毫秒接收系统拖放事件。收到拖放事件时重新查询可见图标并核对最终落点。图标移动、消失或匹配到多个图标时取消发送。文件检查和传输在后台执行。文件仅在用户松手后传给 `tailscale file cp`，并核对目标是本账号在线的 Android 手机。大量文件会按命令行长度分批发送，某一批失败时停止，请核对已收到的文件后再重试。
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

运行程序的 `--check` 参数可自检 Tailscale 和下载目录，退出码 0 表示通过。自检不读写剪贴板。`--install`、`--uninstall` 和 `--receive` 由管理窗口及后台扩展使用。`--sendfiles <文件...>` 与拖放文件使用相同的默认设备和选择窗口。

拖放目标使用 `UIAutomationClient`，因此工程额外引用了 `UIAutomationClient`、`UIAutomationTypes` 和 `WindowsBase`；这些程序集随 .NET Framework 4.8 提供，不需要新增运行时依赖。

## English

Use both updated clients on personal devices belonging to the same Tailscale account. Enable Taildrop in both directions. Install the Android module and grant TailBridge root and notification access. On Windows x64, keep the executable in a permanent location and choose **Install plugin**. Requires .NET Framework 4.8 or 4.8.1. Install or remove the plugin in the helper window. Use the global shortcut to send text, images, files or folders to a phone. Incoming text is applied silently without a notification.

On Android, select an online PC, tap **Paste** or enter text, then tap **Send text**. On Windows, copy text, an image, files or folders, press the global shortcut, then select a phone. After upgrading, reselect Android send targets once. Saved selections now use stable node IDs. No pairing code is required. Incoming text replaces the Windows clipboard silently. Windows reads its clipboard only for a shortcut send. Drag-and-drop uses the supplied selection. The picker receives text, PNG data and paths through a pipe without creating a temporary file. Trust all personal devices on your account.

Copied file and folder selections take priority over image previews and text. Screenshots and copied image content are sent as PNG files (up to 64 MiB). Images and archives go to Taildrop on the phone, without writing to the phone clipboard or creating temporary PNG or ZIP files on the PC.

Press **Ctrl+Shift+C** to send the current clipboard contents while the receiver is running. This global shortcut can override other applications, including terminal copy shortcuts. Click the shortcut field and press Ctrl or Alt (or both), optionally with Shift, plus a letter, digit or F1–F11. Press Enter or click **Save** to apply, or press Esc to cancel. Click **Off** to disable the shortcut or **Reset** to restore the default.

Choose a phone under **Default send device** to skip the picker for drag-and-drop and shortcut sends. The helper checks the account and device IDs and looks up the current address before sending. If the phone is offline or the saved setting only contains an IP address, the picker opens. Reselect your phone after upgrading from an IP-only setting. Choose **Ask every time** to clear the default.

TailBridge places an almost transparent drop target over the official Tailscale tray icon during a drag. Drop files, folders or text on the Tailscale icon in the system tray, then select a phone and click **Send** or press Enter. Press Esc to cancel or use **Refresh** to reload the list. Files go through `tailscale file cp`. Each folder is streamed as a separate ZIP, including hidden files and empty directories. Drive and share roots and folders containing reparse points are unsupported. The overlay depends on UIAutomation locating the official icon, so it can miss auto-hidden taskbars, a collapsed overflow flyout, Explorer restarts, or a display/DPI change. If the icon moves or disappears during a drag, the drop is cancelled. Large selections are split into batches. Check which files arrived before retrying a failed batch. The blue border, **Send** label and drop area stay within the Tailscale icon slot. It never injects into or replaces Tailscale.

Keep the phone unlocked and clocks synchronized. The challenge times out after 30 seconds. Text is limited to 256 KiB and expires after two minutes. If Android blocks background delivery, enable auto-start and unrestricted battery use for TailBridge. Windows archives processed files in the recovery directory described above.
