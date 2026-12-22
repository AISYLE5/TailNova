# TailNova for Windows

Windows x64 原生客户端，使用 C++20、Win32 和 Direct2D 编写，界面与功能与 Linux 客户端保持一致。无需 .NET 或额外的 C++ 运行库。请保留官方 Tailscale 客户端，并确认两台设备能通过 Tailscale 互通。

## 安装与启动

将 `TailNova.exe` 放在固定目录并直接运行即可，无需安装插件。首次打开窗口时会自动启动后台接收器。关闭窗口后，后台接收器继续运行，可由托盘菜单重新打开窗口、发送剪贴板或退出。

- **托盘菜单：** 使用新应用图标，提供「打开 TailNova」「发送剪贴板」「退出 TailNova」。
- **拖到托盘：** 把文件或文本拖到自己的 TailNova 托盘图标上即可发送到默认设备；拖动时托盘图标上方会显示发送提示。
- **开机自启动：** 开启后，将后台接收器加入当前用户的登录启动项。
- **退出：** 使用托盘菜单或 `TailNova.exe --quit`，会停止后台接收器。

## 功能

Windows 与 Linux 从[共享界面定义](../common/ui.hpp)生成状态栏和两张卡片。第一张包含默认设备、收件文件夹和自启动开关，第二张包含快捷键与发送按钮。

- **默认发送设备：** 从同账号、无标签、在线的 Windows、Linux 或 Android 节点中选择。也可以选择「每次询问」：点击「发送剪贴板」、按快捷键、使用托盘菜单或拖到 TailNova 托盘图标时，都会先弹出在线设备选择菜单；本次选择不会改写已保存的默认设备。
- **发送剪贴板：** 窗口里只保留一个「发送剪贴板」按钮；点击它或按默认快捷键 **Ctrl+Shift+Space**，将当前剪贴板中的文字、图片、文件或文件夹发送到默认设备。写入成功后才返回确认，超时或断开不会自动重发。
- **快捷键：** 点击输入框录入组合键，支持 Ctrl 或 Alt 加字母、数字、空格或 F1–F11（Shift 可选）；Enter 保存，Esc 取消，也可停用或恢复默认。组合键被占用或保存失败时保留原设置。
- **文件接收：** 文件接收始终自动进行，后台运行官方 `tailscale file get --conflict=rename --loop`。可在「收件文件夹」选择保存目录（默认系统下载目录下的 `TailNova` 子目录）；重名文件自动改名。
- **开机自启动：** 写入当前用户的登录启动项；关闭窗口不影响后台接收。

文本通过 Tailscale 隧道内 TCP 43821 直传，单条 1–262144 字节 UTF-8；接收端核对来源节点、账号、地址和桌面锁屏状态后写入系统剪贴板。文件、文件夹和图片使用 Taildrop 传输。文本和文件各自按先进先出排队，每个队列最多 32 项、128 MiB，包含正在发送的任务。

剪贴板文本依赖 Tailscale 隧道保护，没有独立应用层加密或配对。请用 Tailscale 访问策略和 Windows 防火墙限制允许访问 43821 端口的设备，不要把端口转发到其他网络。

## 命令行

```powershell
TailNova.exe                 # 显示窗口
TailNova.exe --background    # 仅启动后台接收器
TailNova.exe --send-clipboard
TailNova.exe --send-files PATH...
TailNova.exe --quit
TailNova.exe --check         # 检查 Tailscale 状态和 Tailscale 网卡地址
```

`--check` 只做本机检查，不访问剪贴板、不显示窗口；检查通过时退出码为 0。

## 配置位置

- 设置：`HKCU\Software\TailNova\Clipboard`（默认设备、快捷键、收件文件夹）
- 登录启动项：`HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 下的 `TailNova Clipboard`
- 默认收件文件夹：系统下载目录下的 `TailNova` 子目录

## 构建与验证

在仓库根目录用 PowerShell 7 运行。互操作测试需要 Go 1.27.4+。构建需要 CMake 3.25+、Ninja 和 x64 MinGW-w64。

```powershell
./desktop/windows/build.ps1 -Publish
./tests/windows-native/test.ps1
```

产物为 `dist/TailNova.exe`。发布时被替换的旧文件备份到 `dist/_history/`。
