# TailNova

简体中文 | [English](docs/README.en.md) · [下载](https://github.com/AISYLE5/TailNova/releases)

在已 Root 的 Android 设备上运行 Tailscale。支持文件传输、剪贴板互传和端口绕行

## 安装

手机需使用 ARM64、Android 8.0 或更高版本，并已安装 Magisk 或 KernelSU。KernelSU 版本码 10670 及以上

| 下载文件 | 用途 |
| --- | --- |
| `TailNova-<version>-full.zip` | 完整安装。包含 APK、Root 模块、网络核心，安装时无需下载组件 |
| `TailNova-<version>.zip` | 精简模块，安装时联网下载并校验核心。[更新源](feeds/tailscaled-update.json) |
| `TailNova-<version>.exe` | Windows x64 插件，需与[官方 Tailscale 客户端](https://github.com/tailscale/tailscale)配套使用 |

1. 在 Magisk 或 KernelSU 管理器中从本地安装完整包并重启手机
2. 打开 TailNova，授予 Root 权限，登录 Tailscale 账号

## 使用 TailNova

- **发送**：选择设备发送文件或文本，也可从其他应用分享文件到 TailNova
- **绕行**：按目标 IPv4 地址、协议和端口指定出口接口。匹配的流量绕过 Tailscale
- **设置**：设置路由、ssh、无线调试及接收文件夹
- **系统**：查看本机服务状态，启停服务

## 与电脑互传

安装官方 Tailscale 客户端，下载 `TailNova-<version>.exe` 安装插件

文本通过 Tailscale 网络直传。文件、图片和文件夹使用 Taildrop 传输

- **电脑 → 手机**：按下自定义快捷键即可发送剪贴板中的文本、图片、文件或文件夹。也可拖放到 Tailscale 托盘图标发送
- **手机 → 电脑**：在发送页选择一台设备，输入文本或选择文件即可发送

收到文本会自动写入剪贴板。手机锁屏时也可接收

将在后续版本中添加 Linux 支持

## 致谢

- [tailscale/tailscale](https://github.com/tailscale/tailscale)：提供 tailscaled 客户端接口和 Taildrop 等核心能力
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)：提供模块设计基础
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)：提供 Android 移植、模块实现和更新方案
- [zlib](https://zlib.net)：提供 Windows 的 ZIP/DEFLATE 压缩

## License

本项目采用 [BSD 3-Clause 许可证](https://github.com/AISYLE5/TailNova/blob/main/LICENSE) 发布
