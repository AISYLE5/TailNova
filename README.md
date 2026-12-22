# TailNova

简体中文 | [English](docs/README.en.md)

在已 Root 的 Android 设备上运行 Tailscale。支持 Android、Windows、Linux 互传

## 安装

Android 设备需使用 ARM64 架构，运行 Android 8.0 或更高版本，并已安装 Magisk 或 KernelSU（版本码 10670 及以上）

| 下载文件 | 用途 |
| --- | --- |
| `TailNova-<version>-full.zip` | 完整安装。无需再下载组件 |
| `TailNova-<version>.zip` | 精简模块，安装时[联网下载](feeds/tailscaled-update.json)并校验核心 |
| `TailNova-<version>-amd64.exe` | Windows AMD64（x86-64）安装包（适用于大多数设备）|
| `TailNova-<version>-arm64.exe` | Windows ARM64（AArch64）安装包（ARM 架构设备）|
| `TailNova-<version>-amd64.deb` | Linux AMD64（x86-64）安装包（适用于大多数设备）|
| `TailNova-<version>-arm64.deb` | Linux ARM64（AArch64）安装包（ARM 架构设备）|

TailNova 的 Windows 与 Linux 端自带 Tailscale 内核，无需安装官方 Tailscale 客户端

Android 锁屏时也可接收；Windows 与 Linux 客户端在桌面解锁时可接收

## Android

- **发送**：选择设备发送文件或文本，也可从其他应用分享文件到 TailNova
- **绕行**：按目标 IPv4 地址、协议和端口指定出口接口。匹配的流量绕过 Tailscale
- **设置**：设置路由、ssh、无线调试及接收文件夹
- **系统**：查看本机服务状态，启停服务

## Windows 与 Linux

按下自定义的快捷键发送剪切板的文本、图片或文件

可设定默认发送设备，也可每次选择

Windows可将待发送文件拖至托盘发送

[Windows 客户端说明](desktop/windows/README.md)

[Linux 客户端说明](desktop/linux/README.md)

## 致谢

- [tailscale/tailscale](https://github.com/tailscale/tailscale)：提供 tailscaled 客户端接口和 Taildrop 等核心能力
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)：提供模块设计基础
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)：提供 Android 移植、模块实现和更新方案
- [zlib](https://zlib.net)：提供 Windows 与 Linux 的 ZIP/DEFLATE 压缩

## License

本项目采用 [BSD 3-Clause 许可证](https://github.com/AISYLE5/TailNova/blob/main/LICENSE) 发布
