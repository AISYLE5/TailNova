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

## 文件传输

两端登录同一 Tailscale 账号并保持在线，即可互传。

| 操作 | Android | Windows | Linux |
| --- | --- | --- | --- |
| 发送文本 | 在 TailNova 中输入或粘贴文本 | 复制后按自定义快捷键，或拖到 TailNova 托盘图标 | 复制后按自定义快捷键 |
| 发送文件 | 在 TailNova 中选择文件，或从其他应用分享到 TailNova | 复制后按自定义快捷键，或拖到 TailNova 托盘图标 | 复制后按自定义快捷键；安装 `python3-nautilus` 后也可在 Nautilus 中右键发送 |
| 选择接收设备 | 发送时选择设备 | 发送时选择或添加默认设备 | 发送时选择或添加默认设备 |
| 接收条件 | 锁屏时也可接收 | 需解锁桌面 | 需解锁桌面 |

[Windows 与 Linux 桌面客户端说明](desktop/README.md)

## 共享文件夹（Taildrive）

电脑上选「共享一个文件夹」（Windows：「选择文件夹…」）发布目录；三端从「别人共享给我的」浏览获准访问的共享，不用输入 API 令牌。桌面挂载盘符或目录是可选操作，Android 只在点「保存到手机」后下载。首次使用可在共享页打开[首次教程：照着 JSON 编辑器设置](android/app/src/main/res/raw-b+zh+Hans/taildrive_setup.md)，分别复制两段示例，不用覆盖原策略。需要配置时，点「前往 Tailscale 管理台」自行设置，应用不会弹出开通向导或修改规则。未看到共享不一定是没权限。详见[桌面使用说明](desktop/README.md#taildrive-共享文件夹)。

## 额外功能

### Android

- 接收文件默认保存到系统下载目录下的 `TailNova` 子文件夹，可在设置中更改。升级不会移动已有文件。
- 按目标 IPv4 地址、协议和端口选择出口网卡，让匹配的流量绕过 Tailscale。
- 配置路由、SSH 和无线调试（ADB），查看本机服务状态并启动或停止服务。

### Windows

官方 Tailscale 服务运行时，TailNova 沿用当前用户的连接和设备列表。官方服务已停止或未安装时，则使用自带的内核；首次使用该内核需单独登录。

### Linux

与 Windows 一样，官方 Tailscale 服务运行时沿用现有连接和设备列表；服务停止或未安装时，使用自带内核的独立节点身份。开启「开机自启动」后，后台接收器会在登录桌面时启动。

## 致谢

- [tailscale/tailscale](https://github.com/tailscale/tailscale)：提供 tailscaled 客户端接口和 Taildrop 等核心能力
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)：提供模块设计基础
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)：提供 Android 移植、模块实现和更新方案
- [zlib](https://zlib.net)：提供 Windows 与 Linux 的 ZIP/DEFLATE 压缩

## License

本项目采用 [BSD 3-Clause 许可证](https://github.com/AISYLE5/TailNova/blob/main/LICENSE) 发布
