# TailNova 桌面客户端

Windows 和 Linux 客户端都能与同一 Tailscale 账号下的 Windows、Linux、Android 设备互传剪贴板和文件。安装包自带网络核心和命令行工具，无需另装官方 Tailscale 客户端。

## Windows 安装

按系统架构选择 `TailNova-<版本>-amd64.exe`（x64）或 `TailNova-<版本>-arm64.exe`（ARM64）。安装网络服务需要管理员权限。安装后从开始菜单打开 **TailNova**，在「账号」一行登录。桌面快捷方式和固定到开始菜单可分别选择。

TailNova 使用独立的 `TailNovaCore` 服务、网卡和 `%ProgramData%\TailNova` 节点状态，不复用官方客户端的登录。如果官方服务正在运行，安装器会提示断开并关闭其自启，但不会删除官方客户端或数据。卸载时恢复原启动设置，除非管理员其后另作修改。

升级时先从托盘退出，再运行新安装包。卸载可从 Windows 的「已安装的应用」进行；卸载会清理 TailNova 的服务和当前用户的应用设置，但保留收件文件和节点身份。如需退出本设备的账号，请先运行 `tailnova logout`。

## Linux 安装

适用于使用 systemd、支持 TUN 的 64 位 Linux 图形桌面。桌面程序需要 GTK 4.10+、libadwaita 1.4+ 和 GLib/GIO；剪贴板需要 Wayland 或 X11 会话，不能在纯 SSH 终端中使用。

在 Debian / Ubuntu 的安装包所在目录安装。下面以 1.0.0 为例，实际版本以下载的文件名为准：

```sh
dpkg --print-architecture    # amd64 或 arm64
sudo apt install "./TailNova-1.0.0-$(dpkg --print-architecture).deb"
```

从系统应用菜单打开 **TailNova**，在「账号」一行登录；也可运行 `sudo tailnova up` 并打开输出的授权链接。若当前用户没有管理节点或使用 Taildrop 的权限，运行 `sudo tailnova set --operator="$USER"`。不要用 `sudo` 启动图形界面。

安装包注册 `tailnova-core.service` 并使用独立的 `tailnova0` 网卡，节点状态位于 `/var/lib/tailnova-core`。安装时会停止已运行的官方服务；在 TailNova 卸载前，官方服务不会同时接管网络。升级时用同一条 `apt install` 命令指定新包；卸载用 `sudo apt remove tailnova`。

## 发送与接收

1. 两端登录同一账号并保持在线。在文件管理器复制文件或文件夹，或在其他应用复制文字、图片。
2. 按 **Ctrl+Shift+Space**，或在托盘点「发送剪贴板」。如果「默认发送设备」是「每次询问」，只弹出设备列表，不打开设置；点选目标即发送，按 `Esc` 取消。临时选择不会改变默认设备。已指定默认设备时直接发送，不会自动改发到其他设备。
3. 对方收到的文字会写入剪贴板；图片以 PNG、文件夹以 ZIP 通过 Taildrop 发送。文件保存在系统下载目录的 `TailNova` 子目录，重名自动改名，可在「接收文件夹」更改。**复制文件本身才会发送文件；复制路径只会发送文字。**

设置窗口显示连接状态、本机地址和可发送设备数，按 `F5` 可刷新。关闭窗口不会退出后台接收器；若要停止收发，从托盘选择「退出 TailNova」。开启「开机自启动」后，后台接收器会在当前用户登录桌面时启动。

| 操作 | Windows | Linux |
| --- | --- | --- |
| 选择设备 | 在鼠标位置弹出系统菜单 | 在独立小列表中单击，或用方向键和 `Enter` 选择；切到其他窗口即取消。Wayland 由桌面决定弹出位置，指定默认设备时也可能短暂出现剪贴板提示 |
| 更改快捷键 | 在「设置快捷键」录入组合键，`Enter` 保存，`Esc` 取消 | 通过桌面的 `GlobalShortcuts` 门户设置，首次注册可能需要确认；桌面不支持时可改用托盘或命令 |
| 直接发送文件 | 将文件或文本拖到 TailNova 自己的托盘图标 | 安装 `python3-nautilus` 后，在 Nautilus 文件管理器右键选「通过 TailNova 发送」 |
| 用户设置 | `HKCU\Software\TailNova\Clipboard` | `~/.config/tailnova/config.ini`；自动启动项在 `~/.config/autostart/tailnova.desktop` |

## 命令行与更新

`tailnova status` 查看状态，`tailnova ip -4` 查看地址，`tailnova down` 断开而不注销。Linux 上管理网络状态可能需要 `sudo`。桌面程序的命令如下；Windows 示例在应用安装目录运行，区别于 PATH 上的网络 CLI。

| 操作 | Windows（PowerShell） | Linux |
| --- | --- | --- |
| 打开设置 | `.\TailNova.exe` | `tailnova gui` |
| 后台运行 | `.\TailNova.exe --background` | `tailnova --background` |
| 发送剪贴板 | `.\TailNova.exe --send-clipboard` | `tailnova --send-clipboard` |
| 发送指定文件 | `.\TailNova.exe --send-files "C:\Files\hello.txt"` | `tailnova --send-files ~/Documents/hello.txt` |
| 检查核心与本机网卡 | `.\TailNova.exe --check` | `tailnova --check` |
| 退出桌面程序 | `.\TailNova.exe --quit` | `tailnova --quit` |

「TailNova 版本」检查应用安装包；「Tailscale 内核」只检查网络核心。命令行用 `tailnova update --check` 检查核心；更新时在 Windows 管理员终端运行 `tailnova update`，Linux 运行 `sudo tailnova update`，无需重装桌面程序。中断后的恢复方法见[核心更新说明](../docs/CORE-UPDATES.md)。

## 常见问题

- **设备列表为空：** 在两端运行 `tailnova status`，确认同账号、在线、无标签。列表只显示符合条件的其他 Windows、Linux 或 Android 设备。
- **文本未收到：** 确认对方已运行 TailNova 且桌面已解锁。文本在 Tailscale 隧道内通过 TCP 43821 直传，最大 256 KiB（UTF-8）；接收端成功写入后才确认。未确认不会自动重发，重试前先与对方核实。仅通过 Tailscale 访问策略和防火墙允许可信设备，不要把该端口转发到外部网络。
- **找不到收到的文件：** 先查看设置里的「接收文件夹」，再检查是否有其他程序同时从 Taildrop 收件箱取件。Linux 上托盘不可见时，GNOME 可使用 AppIndicator 扩展。

## 构建与测试

从仓库根目录运行对应平台的命令。每个桌面打包目标都会生成 **amd64 和 arm64 两份安装包**及 SHA-256 清单，输出到 `dist/`；被替换的旧产物在 `dist/_history/`。

### Windows 构建

准备 PowerShell 7、Go、CMake 3.25+、Ninja、NSIS 和 MinGW-w64。ARM64 使用支持 AArch64 的 LLVM-MinGW，可用 `TAILNOVA_LLVM_MINGW` 指向解压目录。

```powershell
python tools/package.py windows
./tests/windows-native/test.ps1
./tests/windows-native/installer-service.ps1
```

### Linux 构建

准备 Go、CMake 3.20+、Ninja、pkg-config、`dpkg-dev` 及 GTK4、libadwaita、zlib 开发包。双架构打包还需要另一架构的 GNU C++ 交叉编译器、开发包和 pkg-config 元数据；只开发本机程序可运行 `bash desktop/linux/build.sh`，不必准备另一套工具链。运行图形测试需要 Xvfb 和 D-Bus。

```sh
python3 tools/package.py linux
bash tests/linux-native/test.sh
```

[common/](common/) 放两端共享的设置定义、设备筛选和传输逻辑；[windows/](windows/) 和 [linux/](linux/) 分别实现 Win32/Direct2D 和 GTK4 桌面集成；[updater/](updater/) 是独立更新器。更多细节见[架构说明](../docs/ARCHITECTURE.md)、[打包依赖](../tools/README.md#本机依赖)和[测试指南](../docs/DEVELOPMENT.md#运行测试)。
