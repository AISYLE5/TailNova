# TailNova

简体中文 | [English](docs/README.en.md)

基于 Tailscale 的跨平台文件、文本传输与 WebDAV 共享，支持 Android、Windows 和 Linux。自带 Tailscale 内核，无需安装官方客户端。

## 安装

从 [GitHub Releases](https://github.com/AISYLE5/TailNova/releases/latest) 获取正式安装包，安装前按[签名校验说明](docs/CORE-UPDATES.md#首次安装制品的独立签名)验证。Windows 和 Linux 请先停止正在运行的官方 Tailscale 服务，再按[桌面指南](desktop/README.md)安装。

Android 端需要已 Root 的 ARM64 设备，系统版本为 Android 8.0 或更高。在 Magisk 或 KernelSU 管理器中安装模块，无需占用 VPN 通道即可接入 Tailscale 网络。

| 文件 | 用途 |
| --- | --- |
| `TailNova-<version>-full.zip` | Android 完整模块，无需额外下载 |
| `TailNova-<version>.zip` | Android 精简模块，需[联网下载](feeds/android-core-update.json) |
| `TailNova-<version>.apk` | Android 独立界面安装包，需搭配模块使用 |
| `TailNova-<version>-amd64.exe` | Windows AMD64（x86-64） |
| `TailNova-<version>-arm64.exe` | Windows ARM64（AArch64） |
| `TailNova-<version>-amd64.deb` | Linux AMD64（x86-64） |
| `TailNova-<version>-arm64.deb` | Linux ARM64（AArch64） |

## 文件传输（Taildrop）

文件和图片通过 Taildrop 发送。Windows 和 Linux 还支持发送文件夹。Android 的发送进度和取消操作仅在通知栏提供，请允许应用通知并开启「发送进度」频道。文本通过加密隧道直传，锁屏也可接收。

- Android：在 TailNova 中发送内容，或从其他应用分享到 TailNova。
- Windows / Linux：复制内容后，通过快捷键或托盘菜单发送。

## 共享文件夹（Taildrive）

[设置访问权限](https://tailscale.com/docs/features/taildrive)后，通过 WebDAV 地址 `http://100.100.100.100:8080/` 共享文件夹。

- Android：使用支持 WebDAV 的客户端访问共享目录。推荐使用 [Material Files](https://github.com/zhanghai/MaterialFiles) 访问共享文件，[Next Player](https://github.com/anilbeesetti/NextPlayer) 播放视频。
- Windows / Linux：支持共享本机文件夹。可自行将 WebDAV 地址映射为网络驱动器或挂载为本地目录。

## 网络功能

- 出口节点：通过指定节点访问互联网，支持使用出口节点时访问本地局域网。
- 子网路由：通过指定节点访问其他局域网内的设备，无需为每台设备安装 Tailscale。
- 绕行规则：支持按 IPv4/IPv6 地址或 CIDR 网段配置绕行规则，使指定流量绕过 Tailscale 隧道，通过系统默认出口或指定网络接口直连。Android / Linux 额外支持按协议及端口匹配流量。
- 远程访问：Android 支持无线 ADB，并可在核心支持时启用 SSH。

## 鸣谢

- [tailscale/tailscale](https://github.com/tailscale/tailscale)：网络核心及 Taildrop、Taildrive 功能。
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)：Android Root 模块与核心移植基础。
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)：Android 应用及模块代码基础。
- [zlib](https://zlib.net)：Windows / Linux 的 ZIP 压缩及 CRC32 校验支持。

## License

本项目采用 [BSD 3-Clause 许可证](https://github.com/AISYLE5/TailNova/blob/main/LICENSE) 发布。
