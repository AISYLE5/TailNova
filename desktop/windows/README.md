# TailNova for Windows

Windows x64 / ARM64 原生客户端，使用 C++20、Win32 和 Direct2D 编写，界面与功能与 Linux 客户端保持一致。无需 .NET 或额外的 C++ 运行库。安装包内置 Tailscale 核心、CLI 和上游锁定的 Wintun 驱动，不依赖官方客户端。

安装完成后点击「打开」，TailNova 会以当前桌面用户身份打开；点「关闭」或静默安装均不会打开窗口。

主界面的「账号」一行可登录或退出当前设备：登录会打开浏览器，退出需确认。安装时会自动注册 **TailNova** 到“所有应用”。快捷方式页面只有「固定到开始菜单」和「创建桌面快捷方式」，两项可独立勾选。勾选后只向当前用户的 Windows 开始菜单请求固定，不打开资源管理器。如果系统尚未索引该应用或拒绝固定，完成页只显示从开始菜单搜索 TailNova 后右键固定的方法，不把创建快捷方式误报为固定成功。不会修改布局数据库、策略或其他固定项。

安装或卸载会先关闭本会话的后台接收器，检查内置核心是否仍被占用。仍在使用的手动命令或其他程序不会被强制结束，也不能跳过必要文件。卸载会清理应用自己的卸载记录、服务、当前桌面用户的 TailNova 设置及匹配的自启动项；不删除收件文件、登录数据或其他程序的注册表项。

## 安装与启动

x64 运行 `TailNova-<version>-amd64.exe`；Windows on Arm 运行 `TailNova-<version>-arm64.exe`，允许安装系统网络服务。安装器只启用 TailNovaCore。它使用独立的受保护管道、TailNova 网卡和 %ProgramData%\TailNova 状态，不采用官方已有登录。若检测到标准位置的官方服务，安装页会提示断开该连接并关闭其自启；官方客户端及数据保留。卸载时恢复原启动设置（管理员另行更改的除外）。未知服务不会被覆盖。安装后打开新终端，运行 `tailnova up` 登录、`tailnova status` 查看状态、`tailnova down` 断开。子命令、选项、输出和返回码来自内置的官方 CLI，无需另装 Tailscale。直接从“所有应用”打开 **TailNova**，在主界面点“登录账号”即可，不再另建登录快捷方式。首次打开窗口时会自动启动后台接收器。关闭窗口后，后台接收器继续运行，可由托盘菜单重新打开窗口、发送剪贴板或退出。

- **托盘菜单：** 和安装包、卸载程序一样保留原彩色图标，提供「打开 TailNova」「发送剪贴板」「退出 TailNova」。
- **拖到托盘：** 把文件或文本拖到自己的 TailNova 托盘图标上即可发送到默认设备；拖动时托盘图标上方会显示发送提示。
- **开机自启动：** 开启后，将后台接收器加入当前用户的登录启动项。
- **退出：** 使用托盘菜单或 `TailNova.exe --quit`，会停止后台接收器。

## 功能

Windows 与 Linux 从[共享界面定义](../common/ui.hpp)生成连接状态和一张设置卡片：账号、默认发送设备、接收文件夹、开机自启动、应用版本、内核版本、设置快捷键。窗口底部没有发送按钮。

- **默认发送设备：** 从同账号、无标签、在线的 Windows、Linux 或 Android 节点中选择。也可以选择「每次询问」：按快捷键、使用托盘菜单或拖到 TailNova 托盘图标时，都会先弹出在线设备选择菜单；本次选择不会改写已保存的默认设备。
- **发送剪贴板：** 使用托盘菜单的「发送剪贴板」或按默认快捷键 **Ctrl+Shift+Space**，将当前剪贴板中的文字、图片、文件或文件夹发送到默认设备。写入成功后才返回确认，超时或断开不会自动重发。
- **快捷键：** 在「设置快捷键」中选择录入组合键，支持 Ctrl 或 Alt 加字母、数字、空格或 F1–F11（Shift 可选）；Enter 保存，Esc 取消，也可停用或恢复默认。组合键被占用或保存失败时保留原设置。
- **文件接收：** 文件接收始终自动进行，后台运行内置 CLI 的 `tailnova file get --conflict=rename --loop`。可在「接收文件夹」选择保存目录（默认系统下载目录下的 `TailNova` 子目录）；重名文件自动改名。
- **开机自启动：** 写入当前用户的登录启动项；关闭窗口不影响后台接收。

文本通过 Tailscale 隧道内 TCP 43821 直传，单条 1–262144 字节 UTF-8；接收端核对来源节点、账号、地址和桌面锁屏状态后写入系统剪贴板。文件、文件夹和图片使用 Taildrop 传输。文本和文件各自按先进先出排队，每个队列最多 32 项、128 MiB，包含正在发送的任务。

剪贴板文本依赖 Tailscale 隧道保护，没有独立应用层加密或配对。请用 Tailscale 访问策略和 Windows 防火墙限制允许访问 43821 端口的设备，不要把端口转发到其他网络。

## 图形程序的专用参数

以下示例在安装目录内调用桌面程序，与 PATH 上的网络 CLI（`tailnova up` 等）分开。

```powershell
.\TailNova.exe                 # 显示窗口
.\TailNova.exe --background    # 仅启动后台接收器
.\TailNova.exe --send-clipboard
.\TailNova.exe --send-files PATH...
.\TailNova.exe --quit
.\TailNova.exe --check         # 检查 Tailscale 状态和 Tailscale 网卡地址
```

`--check` 只做本机检查，不访问剪贴板、不显示窗口；检查通过时退出码为 0。

## 配置位置

- 设置：`HKCU\Software\TailNova\Clipboard`（默认设备、快捷键、收件文件夹）
- 登录启动项：`HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 下的 `TailNova Clipboard`
- 默认收件文件夹：系统下载目录下的 `TailNova` 子目录

## 构建与验证

在仓库根目录用 PowerShell 7 运行。互操作测试需要 Go 1.27.4+。构建需要 CMake 3.25+、Ninja、NSIS (makensis)、Go 与 x64 MinGW-w64。

```powershell
./desktop/windows/build.ps1 -Publish
./tests/windows-native/test.ps1
./tests/windows-native/installer-service.ps1    # 不触碰系统服务的所有权回归测试
python tests/windows-native/installer-e2e.py  # 已有运行中的官方服务时，在临时目录内验证安装、修复和卸载
```

产物为 `dist/TailNova-<version>-amd64.exe`。发布时被替换的旧文件备份到 `dist/_history/`。

升级前先从托盘退出，再运行新版安装器。核心随安装包一起替换，不下载可执行代码；服务状态不在安装目录中。卸载不会清除节点身份，如需撤销节点，先用内置 CLI 登出。

仅升级内置 Tailscale 核心：点「Tailscale 内核 → 检查更新」，或先 `tailnova update --check`，再以管理员身份运行 `tailnova update`。不重装 GUI，不触碰官方服务。若断电中断更新，请在管理员终端运行 `tailnova update --recover`。完整安装包仍可离线安装或修复；重装后请再检查一次核心版本。

### Windows ARM64

GUI、CLI、守护进程、独立更新器及 Wintun DLL 均为原生 ARM64；NSIS 安装引导程序按 Windows 实际架构选择是否继续，不按其自身进程位数判断。两个架构的安装包不能混装。之后使用相同的 `tailnova update` 自动选取 `windows-arm64` 核心，不需要 x64 驱动或官方客户端。

Windows 主机上安装支持 AArch64 的 [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw/releases)，设置 `TAILNOVA_LLVM_MINGW` 为解压目录（或放在 `build/toolchain/llvm-mingw-*/`）。执行 `python tools/package.py windows --arch arm64`；两个架构同时打包用 `--arch all`。可用 `python tests/windows-native/package-arch.py arm64 dist/TailNova-1.0.0-arm64.exe --release dist/core-v1.106.6-r1` 验证安装器内实际五个 PE 文件以及独立升级包。

「TailNova 版本」列出当前应用版本，旁边的「检查更新」只检查正式应用安装包，和下面的 Tailscale 内核通道独立。

设置页标题下显示当前连接状态、本机地址和可发送设备数。账号行仅显示当前登录账号的邮箱（如已提供）；默认设备通过「选择」更改。「设置快捷键」是末行；发送通过现有托盘、快捷键或命令完成，设置页没有发送按钮。状态会在窗口可见时刷新，按 F5 可立即刷新。
