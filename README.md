# TailNova

简体中文 | [English](docs/README.en.md)

TailNova 通过 Tailscale 在 Android、Windows 和 Linux 之间传输文件和文本，也能使用 WebDAV 访问电脑共享的文件夹。

## 安装

Android 端需要已 Root 的 ARM64 设备，系统版本为 Android 8.0 或更高。请在 Magisk 或 KernelSU 管理器中安装模块（不支持 Recovery 刷入）；KernelSU 版本码须达到 10670。模块包含 APK，安装时会尝试自动安装，重启后打开 TailNova 并授予 Root 权限。只安装 APK 或模块无法响应时，仅开放发送恢复页；确认模块正常响应后才开放其他页面。

| 下载文件 | 用途 |
| --- | --- |
| `TailNova-<version>-full.zip` | Android 完整模块，安装时无需额外下载 |
| `TailNova-<version>.zip` | Android 精简模块，包含 APK，安装时需[联网下载](feeds/android-core-update.json) |
| `TailNova-<version>.apk` | Android 独立界面安装包，需与配套模块使用 |
| `TailNova-<version>-amd64.exe` | Windows x86-64 安装包，适用于使用 Intel 或 AMD 处理器的 64 位设备（常见） |
| `TailNova-<version>-arm64.exe` | Windows ARM64 安装包，适用于 64 位 ARM 设备 |
| `TailNova-<version>-amd64.deb` | Linux x86-64 安装包，适用于使用 Intel 或 AMD 处理器的 64 位设备（常见） |
| `TailNova-<version>-arm64.deb` | Linux ARM64 安装包，适用于 64 位 ARM 设备 |

TailNova 自带 Tailscale 内核，无需安装官方客户端。Android 的网络连接和后台收发由 Root 模块负责，不依赖 APK 常驻；开启通知权限后，收到文件可通过通知打开接收文件夹。顶部显示 Tailscale 原生连接状态，「系统」页设备卡片只展示设备及地址信息，可在「服务」分组启停或重启 Tailscale 服务。核心进程异常退出时由监督进程恢复，不再进行自定义网络健康检查。

## 文件传输（Taildrop）

收发设备需登录同一 Tailscale 账号并保持在线。文件通过 Taildrop 发送；剪贴板文本通过 Tailscale 隧道内的 TCP `43821` 直传。

| 操作 | Android | Windows & Linux |
| --- | --- | --- |
| 发送文本 | 在「发送」页输入或粘贴文本后发送 | 复制文本后按快捷键或从托盘选择「发送剪贴板」 |
| 发送文件 | 选择文件、粘贴剪贴板文件或图片，或从其他应用分享到 TailNova | 复制文件或文件夹后按快捷键或选择「发送剪贴板」，也可用 `--send-files` 直接发送文件 |
| 选择接收设备 | 勾选在线设备并按账号记忆；文件可多选，文本选择一台 | 主页设备列表上方可选择「每次选择」或「按勾选」发送；设备开关支持多台在线/离线设备并记忆状态 |
| 接收文本 | 自动接收文本并写入系统剪贴板 | 自动接收文本并写入系统剪贴板 |
| 接收文件 | 锁屏也可自动接收 | 锁屏也可自动接收 |

Windows 与 Linux 共用四页桌面工作区：「主页」显示连接、账号、本机地址、在线/离线设备、发送模式与勾选状态、剪贴板发送、发送进度、接收目录和快捷键；「网络」管理网络偏好；「共享」在同一板块陈列可复制的 WebDAV 地址和本机共享目录，添加、重命名及停止共享均在原板块完成；「设置」管理账号、应用设置及更新。发送模式默认「每次选择」，始终显示在线设备选择器；「按勾选」仅发送给已记忆的设备，未勾选时提示选择。切换模式不改变设备开关。文件与剪贴板共用发送模式，一次捕获、多目标独立显示进度和结果；不会替换离线目标或自动重发。窄窗口自动折叠侧栏。通过侧栏切换页面，点击顶部按钮刷新。

桌面端默认发送快捷键为 `Ctrl+Shift+Space`，可在主页修改。剪贴板图片以 PNG 文件发送，文件夹以 ZIP 发送。Android 保留手动选择的收件目录的原始路径；重置恢复系统下载目录下的 `TailNova`。 系统文件管理器直接打开该目录的原生存储文档地址，不依赖应用自身的文件访问权限。Android 文本发送遇到入队或完成回执丢失时，只按原任务 ID 查询，不重复发送正文；结果未确认时请先核对接收端再重试。 Android 文件发送显示当前文件、接收设备、已确认数量和 Taildrop 实际传输进度；准备阶段显示缓存进度，未知大小不伪造百分比。发送中可以取消文件或文本，停止正在执行的操作及剩余任务。已经确认送达的内容不会撤回；未确认的内容可能已经送达。 文件发送还显示根据 Taildrop 实际字节变化计算的速度；确认成功后自动关闭。选择「后台发送」或退出前台界面后，临时前台服务继续发送，通过发送页或通知栏查看进度、取消发送；任务结束即停止服务。强制停止应用或系统限制后台运行可能中断传输。

## 共享文件夹（Taildrive）

| 操作 | Android | Windows & Linux |
| --- | --- | --- |
| 共享本机文件夹 | 不支持共享本机文件夹 | 首次授权后，在「共享」中选择本机目录共享 |
| 访问其他设备文件夹 | 复制 WebDAV 链接，用 Material Files 等 WebDAV 客户端访问 | 复制 WebDAV 地址，自行挂载为网络驱动器 |

WebDAV 地址为 `http://100.100.100.100:8080/`，无需单独的用户名或密码。

Windows 上，共享文件服务由当前登录用户的 TailNova 托盘按需启动，以普通用户权限访问目录。关闭主窗口或锁屏不会中断共享，退出托盘、注销或断开桌面会话会停止文件服务。详见[桌面使用说明](desktop/README.md#taildrive-共享文件夹)。

## 绕行规则

Android 在「网络」页的「网络连接」分组中进入「绕行规则」管理页，支持按目的 IPv4 地址/CIDR、TCP 或 UDP、目标端口和出口接口设置规则，还可指定适用的本机 IPv4 网段、单独启停规则或暂停全部规则。Windows/Linux 在「网络 → 绕行规则」设置最多 16 个目的 IPv4 地址或 CIDR；使用自带核心及出口节点时，将允许的匹配流量交回系统本地路由，未使用出口节点时仅保存规则。桌面不支持按端口、域名或指定应用绕行，也不允许绕过 Tailnet、受保护的路由或管理员强制的出口节点。

## 平台功能差异

| 项目 | Android | Windows | Linux |
| --- | --- | --- | --- |
| 网络连接 | 使用 Root 模块提供的内核；「系统」页可启停、重启守护进程 | 仅使用 TailNova 自带内核，官方服务活动时自带服务停止 | 同 Windows |
| 默认收件目录 | 系统下载目录下的 `TailNova` 子目录，可在设置中更改 | 系统下载目录下的 `TailNova` 子目录，可在主页更改 | 系统下载目录下的 `TailNova` 子目录，可在主页更改 |
| 后台启动 | 开机时由 Root 模块启动后台服务，无需打开 APK | 开启「开机自启动」后，当前用户登录 Windows 时启动托盘接收器 | 开启「开机自启动」后，当前用户登录图形桌面时启动后台接收器 |
| 应用与内核更新 | 「系统」页可检查和更新模块内的 tailscaled；APK 随模块安装，也可手动安装配套 APK | 「设置」分别检查应用安装包和自带核心更新 | 同 Windows |

桌面端只连接 TailNova 自带内核，首次使用时独立登录。为避免两个 VPN 在同一系统争用网络，官方 Tailscale 服务实际活动（运行、启动中或尚未停止等）时，TailNova 拒绝启动或停止自身网络服务；无论两个服务的启动顺序如何，官方服务及其配置都不由 TailNova 停启或修改。服务已停止时不因自动启动设置而告警。若要恢复 TailNova，请先手动停止官方服务，再启动 TailNova 服务：Windows 在管理员 PowerShell 中依次执行 `Stop-Service -Name Tailscale`、`Start-Service -Name TailNovaCore`；Linux 依次执行 `sudo systemctl stop tailscaled.service`、`sudo systemctl start tailnova-core.service`。正常安装不报告服务状态；打开应用后会提示相关状态，并提供分别复制停止和启动命令的按钮，仅复制、不执行。与官方 Tailscale 设备的网络互通及 Taildrop、Taildrive、管理控制台兼容性不变；关闭主窗口不会停止后台接收器，从托盘退出 TailNova 才停止其桌面收发，系统网络服务独立运行。

三端均可选择或发布出口节点、允许出口节点局域网访问、发布或接受子网路由、接受 Tailscale DNS、阻止入站连接、打开管理控制台与 DNS 控制台，以及复制本机 IPv4/IPv6 地址；Android 的控制台和地址位于「系统」页，桌面端位于「网络」页。Android 还可在「设置」管理 Tailscale SSH、无线调试（ADB）和 Web 客户端。

[Windows 与 Linux 桌面客户端说明](desktop/README.md)

## 致谢

- [tailscale/tailscale](https://github.com/tailscale/tailscale)：tailscaled 客户端及 Taildrop、Taildrive 等核心能力
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)：模块设计基础
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)：部分 Android 应用和模块代码
- [zlib](https://zlib.net)：提供 Windows 与 Linux 的 ZIP/DEFLATE 压缩

## License

本项目采用 [BSD 3-Clause 许可证](https://github.com/AISYLE5/TailNova/blob/main/LICENSE) 发布
