# Tailscaled Reborn

简体中文 | [English](docs/README.en.md) · [下载](https://github.com/AISYLE5/tailscaled-reborn/releases)

在已 Root 的 Android 设备上运行 Tailscale，无需 Google Play 服务。随附的 TailBridge 支持文件传输、Windows 剪贴板互传和按端口绕行。

## 安装与升级

需要 ARM64、Android 8.0 及以上，以及 Magisk 或 KernelSU（版本码 ≥ 10670）。

1. 下载完整包 `-full.zip`，在 Magisk 或 KernelSU 中从本地安装并重启。仅安装 APK 无法启动服务。
2. 打开 TailBridge，授予 Root 权限，在 **系统** 页开启 **运行 tailscaled** 并登录。

升级模块和应用时直接覆盖安装新版 ZIP。**系统 → 软件 → 检查更新** 仅更新守护进程。

## 使用 TailBridge

- **发送**：选择设备发送文件或文本，也可从其他应用分享文件到 TailBridge。
- **绕行**：按目标 IPv4 地址、协议和端口指定出口接口。匹配的流量绕过 Tailscale，请仅在可信网络使用。
- **设置**：在 **Taildrop** 中打开或更换接收目录。文件默认静默保存到 `Download/Tailscale`。
- **系统**：查看本机地址、网络健康和服务状态，启停或重启守护进程。

## 与 Windows 互传

保留官方 Tailscale 客户端，打开 [Windows 版 TailBridge](desktop/windows/Native/README.md)，点 **安装插件** 并将手机设为默认发送设备。

文本通过 Tailscale 网络直传，无需配对。两端需使用同一账号并允许对方访问 TCP 43821，详见[连接与权限](docs/DEVELOPMENT.md#剪贴板直传)。文件、图片和文件夹继续使用 Taildrop。

- **电脑 → 手机**：按 **Ctrl+Shift+C** 立即发送剪贴板中的文本、图片、文件或文件夹，无需确认。也可拖放到 Tailscale 托盘图标。
- **手机 → 电脑**：在 **发送** 页选择一台同账号的在线电脑，输入或粘贴文本，点 **发送文本**。

**收到文本会覆盖剪贴板。** 手机重启并首次解锁后，锁屏时也能接收。同账号下能访问此端口的其他在线电脑也可以写入手机剪贴板，请按需限制设备访问权限。

**开发者** · [开发指南](docs/DEVELOPMENT.md) · [Windows 打包](tools/windows/README.md)

## 致谢与许可

感谢 [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)、[anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)、[kxxt](https://github.com/kxxt) 的 Android 移植，以及 [Tailscale 项目](https://github.com/tailscale/tailscale)。也感谢 Magisk 与 libsu、KernelSU、jq 和 [Outfit 字体](android/app/OFL-Outfit.txt)的维护者。

本独立项目与 Tailscale Inc. 无关联。Tailscale 是 Tailscale Inc. 的商标。本项目采用 [BSD 3-Clause 许可](LICENSE)；随包组件的许可见[第三方声明](docs/THIRD-PARTY-NOTICES.md)。
