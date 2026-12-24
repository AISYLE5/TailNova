# TailNova

简体中文 | [English](docs/README.en.md)

TailNova 通过 Tailscale 在 Android、Windows 和 Linux 之间传输文本和文件，也能在三端通过 WebDAV 客户端访问电脑共享的文件夹。

## 安装

Android 端需要已 Root 的 ARM64 设备，系统版本为 Android 8.0 或更高。使用 Magisk 或 KernelSU 安装模块；KernelSU 版本码须达到 10670。

| 下载文件 | 用途 |
| --- | --- |
| `TailNova-<version>-full.zip` | Android 完整模块，已包含内核，安装时无需额外下载 |
| `TailNova-<version>.zip` | Android 精简模块，安装时需[联网下载内核](feeds/tailscaled-update.json) |
| `TailNova-<version>-amd64.exe` | Windows x86-64 安装包，适用于使用 Intel 或 AMD 处理器的 64 位电脑 |
| `TailNova-<version>-arm64.exe` | Windows ARM64 安装包，适用于 64 位 ARM 设备 |
| `TailNova-<version>-amd64.deb` | Linux x86-64 安装包，适用于使用 Intel 或 AMD 处理器的 64 位电脑 |
| `TailNova-<version>-arm64.deb` | Linux ARM64 安装包，适用于 64 位 ARM 设备 |

TailNova 可使用内置的 Tailscale 内核，无需另装官方客户端。

Android 的 TailNova 进程仅存在于模块，将 APP 省电策略改为'禁止后台运行'仍可正常工作，开启通知权限仍可获取文件接收消息并点击消息打开接收文件夹

## 文件传输（Taildrop）

两台设备登录同一 Tailscale 账号并保持在线即可互传。文件通过 Taildrop 发送；文本使用 TCP 端口 `43821`。

| 操作 | Android | Windows | Linux |
| --- | --- | --- | --- |
| 发送文本 | 在 TailNova 中输入或粘贴文本 | 复制后按自定义快捷键 | 复制后按自定义快捷键 |
| 发送文件 | 在 TailNova 中选择文件，或从其他应用分享到 TailNova | 复制后按自定义快捷键 | 复制后按自定义快捷键 |
| 选择接收设备 | 发送时选择设备 | 发送时选择或设置默认设备 | 发送时选择或设置默认设备 |
| 接收条件 | 锁屏时也可接收 | 需解锁桌面 | 需解锁桌面 |

## 共享文件夹（Taildrive）

| 操作 | Android | Windows | Linux |
| --- | --- | --- | --- |
| 共享本机文件夹 | 不支持发布 | 在「我共享的」中点「添加文件夹」，命名后发布 | 在「我共享的」中点「添加文件夹」，命名后发布 |
| 访问他人共享 | 在「设置 → Taildrive」复制 WebDAV 地址，用 Material Files 等 WebDAV 客户端访问 | 在「共享给我的」复制 WebDAV 地址，交给自己的 WebDAV 客户端 | 在「共享给我的」复制 WebDAV 地址，交给自己的 WebDAV 客户端 |

首次使用：打开 https://console.tailscale.com/admin/acls/file ，对照 [Taildrive 首次配置](docs/taildrive/setup.zh.md)，把配置合并到现有规则中，不要覆盖原策略。三端 WebDAV 地址均为 `http://100.100.100.100:8080/`，无需单独的用户名或密码。示例允许同一网络的设备读取、修改或删除已共享文件夹内的文件。TailNova 不会替你修改策略，也不需要 API 令牌。

Windows 自带核心需要当前用户的 TailNova 托盘在后台运行；关闭主窗口和锁屏不会中断共享。

对远程共享的访问，三个平台的 TailNova 都只提供 WebDAV 地址，不代替文件管理器浏览、映射或挂载远程目录。详见[桌面使用说明](desktop/README.md#taildrive-共享文件夹)。

## 绕行规则

Android 在「网络 → 绕行规则」进入独立管理页，支持目的 IPv4/CIDR、协议、端口和出口接口。Windows/Linux 在「网络 → 绕行规则」设置目的 IPv4 地址或 CIDR，使用自带核心的出口节点时将允许的匹配流量交回系统路由；不支持端口、域名或指定应用，不适用于官方核心。

## 平台功能差异

| 项目 | Android | Windows | Linux |
| --- | --- | --- | --- |
| 网络连接 | 使用 Root 模块提供的内核 | 通过设置明确选择官方或自带内核，只启用所选服务 | 同样明确选择官方或自带内核，systemd 持久互斥 |
| 默认收件目录 | 系统下载目录下的 `TailNova` 子目录，可在设置中更改 | 自带内核默认保存到「下载」下的 `TailNova`；使用官方服务时保存到「下载」 | 系统下载目录下的 `TailNova` 子目录，可在设置中更改 |
| 后台启动 | 开机时由 Root 模块启动后台服务 | 开启「开机自启动」后，在登录 Windows 时启动后台接收器 | 开启「开机自启动」后，在登录图形桌面时启动后台接收器 |

桌面端的官方服务和自带内核使用独立的节点身份，首次切换到自带内核时需要单独登录。三端均可管理出口节点、子网路由、Tailscale DNS 与入站连接设置；Windows 和 Linux 在「网络」页还可打开管理控制台和 DNS 控制台、复制本机 IPv4/IPv6 地址。Android 还可管理 SSH 和无线调试（ADB），或按目标 IPv4 地址、协议和端口选择出口网卡。

[Windows 与 Linux 桌面客户端说明](desktop/README.md)

## 致谢

- [tailscale/tailscale](https://github.com/tailscale/tailscale)：tailscaled 客户端和及 Taildrop、Taildrive 等核心能力
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)：模块设计基础
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)：部分 Android 应用和模块代码
- [zlib](https://zlib.net)：提供 Windows 与 Linux 的 ZIP/DEFLATE 压缩

## License

本项目采用 [BSD 3-Clause 许可证](https://github.com/AISYLE5/TailNova/blob/main/LICENSE) 发布
