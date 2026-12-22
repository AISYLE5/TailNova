# TailNova for Linux

Linux 桌面客户端，使用 C++20、GTK4 和 libadwaita 编写。与 Windows 客户端一样，它保留官方 Tailscale 客户端，只补充剪贴板文本直传和 Taildrop 文件互传。

## 系统要求

- 64 位 Linux 桌面（主要验证环境为 Ubuntu 26.04 / GNOME 50，Wayland 或 X11 会话）
- 官方 [Tailscale](https://tailscale.com/download/linux) 客户端已安装、登录并运行
- GTK 4.10+、libadwaita 1.4+、GLib/GIO
- 一个可用的桌面会话。剪贴板需要图形显示，不能只在纯 SSH 终端中运行

全局快捷键通过 XDG Desktop Portal 的 `GlobalShortcuts` 注册，由桌面环境保存和管理。GNOME 首次绑定时会弹出「Add Keyboard Shortcuts」确认框，确认后生效；之后可在系统设置中 TailNova 的快捷键页面调整。桌面不支持该门户时，窗口按钮、托盘菜单和命令行仍可使用。

## 安装与启动

在仓库根目录构建 `.deb` 后安装：

```sh
python3 tools/package.py linux
sudo apt install ./dist/TailNova-1.0.0.deb
```

安装包会安装 `/usr/bin/tailnova`、桌面入口和托盘图标。`tailscale` 是推荐依赖，但官方软件源需要按 Tailscale 文档自行配置。

文件收发需要当前桌面用户有权调用 Tailscale 的文件接口。若官方 CLI 报 `Access denied: file access denied`，可由管理员执行一次 `sudo tailscale set --operator="$USER"`，将当前用户设为 Tailscale 操作员。此授权持续生效，允许该用户管理 Tailscale。请勿用 root 启动桌面客户端。剪贴板文本直传无需此项文件权限。

启动后：

1. 在「Tailscale」区域确认已连接并刷新状态。
2. 在「发送设备」选择默认在线设备。
3. 把文字、图片、文件或文件夹复制到剪贴板，按 `Ctrl+Shift+Space` 或点击「发送剪贴板」。
4. 对方发来的文本会自动写入桌面剪贴板；文件默认保存到系统下载目录下的 `TailNova` 子目录（通常是 `~/Downloads/TailNova`），可在「收件文件夹」更改。

关闭窗口只会隐藏窗口，后台仍保持单实例运行，以便继续接收文本和文件。要完全退出，请使用托盘菜单或 `tailnova --quit`。

## 功能

- **剪贴板文本**：发送到同账号、无标签、在线的 Windows、Linux 或 Android 节点。文本通过 Tailscale 隧道内 TCP 43821 直传，单条 1–262144 字节 UTF-8；接收端写入成功后确认，未确认时提示，不自动重发。
- **接收文本**：后台监听本机 `tailscale0` 地址的 43821 端口，核对来源节点、账号、目标节点和当前 Tailscale 状态后写入桌面剪贴板。桌面锁屏时暂停接收。
- **剪贴板图片**：从桌面剪贴板读取图片，重新编码为 PNG 后以 Taildrop 发送，不移动或改写原内容。
- **剪贴板文件**：从文件管理器复制的本地文件或文件夹可作为一组 Taildrop 发送；文件夹在流式 ZIP 中打包，保留目录名、空目录和隐藏文件，拒绝符号链接。
- **Taildrop 收件**：始终在后台运行 `tailscale file get --conflict=rename --loop`，自动接收对方发来的文件。可在「收件文件夹」更改保存目录；重名文件自动改名。
- **全局快捷键**：默认 `Ctrl+Shift+Space`，由桌面门户管理；已设置默认设备时直接发送，设备离线时提示失败。窗口「快捷键」区域的「修改…」按钮会打开系统键盘设置，由门户保存新的组合键。
- **每次询问**：在「默认发送设备」中选择「每次询问」后，点击「发送剪贴板」、按全局快捷键、使用托盘菜单或从 Nautilus 发送文件时，都会先弹出在线设备列表；本次选择不会改写默认设备。
- **自动启动**：开启后写入 XDG 自动启动项，登录桌面时运行 `tailnova --background`。
- **托盘图标**：通过 StatusNotifierItem/DBusMenu 提供「打开」「发送剪贴板」「退出」。Ubuntu 可使用系统自带的 AppIndicator 扩展显示。
- **Nautilus**：安装 `python3-nautilus` 后，文件右键菜单会提供「通过 TailNova 发送」，复用 `tailnova --send-files`。

发送队列按先进先出执行，最多 32 项、128 MiB，包含正在发送的任务。发送线程按需启动，队列清空后退出。文本和文件共享同一队列，文件传输期间不会打断顺序。

## 命令行

```sh
tailnova                 # 显示窗口（已有实例时激活它）
tailnova --background    # 仅保持后台服务，不显示窗口
tailnova --send-clipboard
tailnova --send-files PATH...
tailnova --quit
tailnova --check         # 检查 Tailscale 状态和 tailscale0 地址
tailnova --version
```

`tailnova --check` 只读查询 LocalAPI 和 `tailscale0`，不访问剪贴板，不启动 GUI，也不写入配置；检查通过时退出码为 0。

## 配置与状态路径

- 配置：`~/.config/tailnova/config.ini`
- XDG 自动启动项：`~/.config/autostart/tailnova.desktop`
- Tailscale 的 `file get --loop` 子进程随 TailNova 后台服务持续运行；退出程序会结束该子进程。

## 构建与测试

依赖（Ubuntu）：

```sh
sudo apt install cmake ninja-build pkg-config libgtk-4-dev libadwaita-1-dev \
    zlib1g-dev libglib2.0-dev xvfb dbus-x11 unzip
```

构建、单元测试、协议集成测试和 GTK 剪贴板测试：

```sh
./desktop/linux/build.sh -Tests
bash tests/linux-native/test.sh
```

打包（需要 `dpkg-deb`）：

```sh
python3 tools/package.py linux
```

产物为 `dist/TailNova-<version>.deb`。变化前的同名产物会备份到 `dist/_history/`。

## 文件结构

| 文件 | 职责 |
| --- | --- |
| [../common/](../common/) | 两端共享页面布局、文案、设备选择、托盘命令、状态解析、剪贴板协议、队列、文件分批和流式 ZIP |
| `localapi.cpp`、`platform.cpp` | LocalAPI、`tailscale0` 发现、XDG 配置与自动启动 |
| `transport.cpp`、`process.cpp`、`archive.cpp` | 套接字等待、Taildrop CLI 子进程、自动收件线程、文件遍历与读取 |
| `receiver.cpp` | 绑定 Tailscale 地址的剪贴板监听器，以及基于 netlink 的地址变化通知 |
| `clipboard.cpp` | 通过 GDK4 读写剪贴板文本、图片和文件列表 |
| `shortcuts.cpp` | XDG GlobalShortcuts Portal 注册与激活回调 |
| `tray.cpp` | StatusNotifierItem 与 DBusMenu |
| `core.cpp` / `ui.cpp` | 发送队列、后台收件、设置和 GTK4 窗口 |
| `nautilus-taildrop.py` | 可选的 Nautilus 右键菜单，仅调用原生客户端 |

## 排查

1. `tailnova --check` 显示 offline 或退出码非 0：确认 `tailscale up` 成功，且 `tailscale0` 上有 `100.64.0.0/10` 地址。
2. 发送按钮禁用：先刷新状态并选择一个在线设备。只有同账号、无标签且在线的 Windows、Linux 或 Android 节点会出现在列表中。
3. 文本发送失败：确认两端都安装配套版本，接收端正在运行 TailNova；检查两端 TCP 43821 未被防火墙阻止。
4. 全局快捷键不可用：确认 `xdg-desktop-portal` 及 GNOME 后端正在运行且支持 `GlobalShortcuts`；可改用窗口按钮或托盘菜单。
5. 自动收件后没有文件：确认官方 Tailscale 命令行可执行 `tailscale file get --conflict=rename <目录>`，并关闭其他正在抢占收件箱的接收器。

剪贴板文本依赖 Tailscale 隧道保护，没有独立应用层加密或配对。请用 Tailscale 访问策略和防火墙限制允许访问 43821 端口的设备；不要把端口转发到其他网络。文件、文件夹和图片仍通过 Taildrop 传输。
