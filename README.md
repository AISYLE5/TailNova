# TailNova

简体中文 | [English](docs/README.en.md)

基于 Tailscale 的跨平台文件、文本传输与 WebDAV 共享，支持 Android、Windows 和 Linux，自带 Tailscale 内核，无需安装官方客户端。

## 安装

Android 端需要已 Root 的 ARM64 设备，系统版本为 Android 8.0 或更高。在 Magisk 或 KernelSU 管理器中安装模块。

| 文件 | 用途 |
| --- | --- |
| `TailNova-<version>-full.zip` | Android 完整模块，无需额外下载 |
| `TailNova-<version>.zip` | Android 精简模块，需[联网下载](feeds/android-core-update.json) |
| `TailNova-<version>.apk` | Android 独立界面安装包，需搭配模块使用 |
| `TailNova-<version>-amd64.exe` | Windows AMD64（x86-64，常见） |
| `TailNova-<version>-arm64.exe` | Windows ARM64 |
| `TailNova-<version>-amd64.deb` | Linux AMD64（x86-64，常见） |
| `TailNova-<version>-arm64.deb` | Linux ARM64 |

## 文件传输（Taildrop）

收发设备需登录同一 Tailscale 账号并保持在线。支持文本、图片、文件及文件夹传输，锁屏也可接收。文件通过 Taildrop 发送，文本通过加密隧道直传。

- Android：在 TailNova 中发送内容，或从其他应用分享到 TailNova。
- Windows / Linux：复制内容后，通过快捷键或托盘菜单发送。

## 共享文件夹（Taildrive）

连接 Tailscale 并获得访问权限后，通过 WebDAV 地址 `http://100.100.100.100:8080/` 访问共享。

- Android：使用支持 WebDAV 的客户端访问共享。推荐使用 [Material Files](https://github.com/zhanghai/MaterialFiles) 访问共享文件，[Next Player](https://github.com/anilbeesetti/NextPlayer)播放视频。
- Windows / Linux：支持发布共享文件夹，通过 WebDAV 映射为网络驱动器。

## 绕行规则

- Android：支持按目的 IPv4/CIDR、协议、端口、出口接口及本机 IPv4 网段绕行，支持单独启停或暂停全部规则。
- Windows / Linux：支持最多 16 条目的 IPv4/CIDR 规则，仅在使用出口节点时生效，不绕过 Tailnet、受保护路由或管理员强制的出口节点。

## 平台功能差异

- Android：由 Root 模块管理核心及后台服务，额外支持 Tailscale SSH、无线 ADB 和 Web 客户端设置。
- Windows / Linux：核心独立运行，支持托盘后台收发及应用与核心独立更新。

三端均支持出口节点、出口节点局域网访问、子网路由、Tailscale DNS、阻止入站连接及核心更新。

## 鸣谢

- [tailscale/tailscale](https://github.com/tailscale/tailscale)：网络核心及 Taildrop、Taildrive 功能。
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)：Android Root 模块与核心移植基础。
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)：Android 应用及模块代码基础。
- [zlib](https://zlib.net)：Windows / Linux 的 ZIP 压缩及 CRC32 校验支持。

## License

本项目采用 [BSD 3-Clause 许可证](https://github.com/AISYLE5/TailNova/blob/main/LICENSE) 发布。
