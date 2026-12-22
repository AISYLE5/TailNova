# TailNova

简体中文 | [English](docs/README.en.md) · [下载](https://github.com/AISYLE5/TailNova/releases)

在已 Root 的 Android 设备上运行 Tailscale。支持文件传输、剪贴板互传和端口绕行

## 安装

手机需使用 ARM64、Android 8.0 或更高版本，并已安装 Magisk 或 KernelSU。KernelSU 版本码 10670 及以上

| 下载文件 | 用途 |
| --- | --- |
| `TailNova-<version>-full.zip` | 完整安装。包含 APK、Root 模块、网络核心，安装时无需下载组件 |
| `TailNova-<version>.zip` | 精简模块，安装时联网下载并校验核心。[更新源](feeds/tailscaled-update.json) |
| `TailNova-<version>-amd64.exe` | Windows x64 安装包，内置网络核心、CLI 和 Wintun 驱动 |
| `TailNova-<version>-arm64.exe` | Windows ARM64 安装包，内置同架构核心、CLI 和 Wintun 驱动 |
| `TailNova-<version>-amd64.deb` | Linux amd64（x86-64）DEB 安装包，内置网络核心、CLI 和 systemd 服务 |
| `TailNova-<version>-arm64.deb` | Linux ARM64（aarch64）DEB 安装包，内置同架构核心、CLI 和 systemd 服务 |

1. 在 Magisk 或 KernelSU 管理器中从本地安装完整包并重启手机
2. 打开 TailNova，授予 Root 权限，登录 Tailscale 账号

## 使用 TailNova

- **发送**：选择设备发送文件或文本，也可从其他应用分享文件到 TailNova
- **绕行**：按目标 IPv4 地址、协议和端口指定出口接口。匹配的流量绕过 Tailscale
- **设置**：设置路由、ssh、无线调试及接收文件夹
- **系统**：查看本机服务状态，启停服务

## 与电脑互传

无需安装官方客户端。Windows 运行安装包，然后在新终端运行 `tailnova up`（或打开 TailNova，在「账号」一栏选择「登录账号」）；Linux 安装 .deb 后执行 `sudo tailnova up`，按显示的链接登录。

Windows ↔ Windows、Windows ↔ Linux、Linux ↔ Linux 均可双向传输，也可与 Android 互传。两台电脑需登录同一 Tailscale 账号，使用无标签的在线节点。文本直传需要双方运行 TailNova 并允许隧道内 TCP 43821。图片、文件和文件夹通过 Taildrop 发送，文件夹会打包为 ZIP

- Windows 与 Linux 客户端使用同一套界面和核心功能：选择默认发送设备，发送剪贴板中的文字、图片、文件或文件夹；关闭窗口后保留后台服务，可在托盘菜单重新打开、发送剪贴板或退出。Windows 额外支持把文件或文本拖到自己的 TailNova 托盘图标发送
- **从电脑发送**：默认快捷键 `Ctrl+Shift+Space` 或窗口里的「发送剪贴板」按钮；默认设备可选「每次询问」，每次发送前选择本次使用的设备。Windows 还可用托盘拖放，Linux 还可用 Nautilus 右键菜单
- **在电脑接收**：收到的文本自动写入剪贴板，文件通过「文件接收」自动接收

手机锁屏时也可接收文本；Windows 与 Linux 客户端在桌面解锁时写入。文件接收始终自动进行，可在「文件接收」中更改收件文件夹。详见 [Windows 客户端说明](desktop/windows/README.md) 与 [Linux 客户端说明](desktop/linux/README.md)

## 致谢

- [tailscale/tailscale](https://github.com/tailscale/tailscale)：提供 tailscaled 客户端接口和 Taildrop 等核心能力
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)：提供模块设计基础
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)：提供 Android 移植、模块实现和更新方案
- [zlib](https://zlib.net)：提供 Windows 与 Linux 的 ZIP/DEFLATE 压缩

## License

本项目采用 [BSD 3-Clause 许可证](https://github.com/AISYLE5/TailNova/blob/main/LICENSE) 发布
