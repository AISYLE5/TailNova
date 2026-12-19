# Tailscaled Reborn

简体中文 | [English](docs/README.en.md)

<!-- 请与 docs/README.en.md 同步 -->

Tailscaled Reborn 让已 Root 的 Android 设备运行 Tailscale 守护进程。模块负责安装和监控守护进程，随附的 TailBridge 应用负责管理服务、收发文件和文本。TailBridge 使用现有的 Tailscale 账号，不依赖 Google Play 服务。应用和模块提示支持简体中文与英文。上游命令、日志和部分外部错误保留原文。

**支持范围：** 已 Root 的 Android 设备和 Windows 桌面助手。仓库保留上游的 Linux 桌面脚本，但本分支暂不维护或提供 Linux 桌面集成支持。

## 本分支与上游的关系

| 项目 | 提供什么 |
| --- | --- |
| [AISYLE5/tailscaled-reborn](https://github.com/AISYLE5/tailscaled-reborn) | 本仓库是独立维护的分支。[模块 ZIP、TailBridge 和 Android 守护进程](https://github.com/AISYLE5/tailscaled-reborn/releases)在这里发布。Root 管理器使用[模块更新清单](https://raw.githubusercontent.com/AISYLE5/tailscaled-reborn/main/update.json)，精简包安装和守护进程更新使用[守护进程发布清单](https://raw.githubusercontent.com/AISYLE5/tailscaled-reborn/main/tailscale-latest.json)。本分支新增简体中文本地化、Windows 剪贴板互联和按端口绕行。 |
| [paras-moharle/tailscaled-reborn](https://github.com/paras-moharle/tailscaled-reborn) | 本仓库的直接上游，用于追溯代码和合并变更，不是本分支默认的下载或更新来源。 |
| [tailscale/tailscale](https://github.com/tailscale/tailscale) | Tailscale 官方源码。构建 Android 守护进程时，在这份源码上应用 Android 移植补丁。 |

**模块更新和守护进程更新是两回事。** 刷入新版 ZIP 会更新模块和 TailBridge。应用内的 **系统 → 检查更新** 只更新守护进程。更新后会做健康检查；如果新版本无法启动，会尝试回滚。

## 安装与升级

- **要求：** Android 8.0 或更高版本、arm64 设备，以及 Magisk 或 KernelSU（KernelSU 版本代码至少为 10670）。不支持 32 位设备。仅安装 APK 不会安装守护进程。
- **安装包：** 从[本分支发布页](https://github.com/AISYLE5/tailscaled-reborn/releases)下载以 `-full.zip` 结尾的完整包，也可使用本地构建生成在 `dist/` 中的 ZIP。完整包内含 TailBridge、`tailscaled` 和 `jq`，支持离线安装。精简包安装时会从本仓库下载守护进程和 `jq`。在线安装和守护进程更新要求设备支持 curl 验证 HTTPS 证书，并强制核对发布的 SHA256SUMS。验证失败时保留原版本。如果对应的 Android 预发布版本还未上线，或手机无法访问，请使用完整包。

1. 在 Magisk 或 KernelSU 中打开 **模块 → 从本地安装**，选择 ZIP 并重启。不要在 Recovery 中刷入。
2. 打开 **TailBridge** 并授予 Root 权限。Android 13 及以上如需收到文件接收通知，请允许通知权限。
3. 在 **系统 → 运行 tailscaled** 中启动守护进程，点按 **登录**，在浏览器里完成认证。

**升级：** 直接覆盖刷入新版模块。卸载模块可能清除守护进程的登录状态。如果从上游项目或不同签名的版本迁移，Android 可能拒绝覆盖 TailBridge，此时安装程序会保留原应用。如果要单独卸载旧应用，请先记下接收目录和偏好。卸载应用会清除本地设置。替换用的 APK 位于 ZIP 内的 `app/TailBridge.apk`。

## 使用 TailBridge

- **发送：** 选择一台或多台设备后发送文件，也可从其他 Android 应用分享文件到 TailBridge。传输窗口会显示进度和送达结果。
- **DNS：** 在设置中选择「打开控制台的 DNS 设置」，会在浏览器打开 Tailscale 管理控制台。TailBridge 不再需要 DNS API 令牌。
- **设置：** 管理路由接受、阻止入站连接、Tailscale SSH 和网页客户端。外观支持系统配色和可选的纯黑模式。
- **系统：** 启停或重启守护进程，查看本机地址、中继和进程监控状态，登录或退出，以及更新或回滚守护进程。守护进程或 Taildrop 接收服务意外停止时，监控会尝试重启。长按应用顶部的版本信息可查看日志。

### Android 与 Windows 文件和剪贴板互传

- [TailBridge](desktop/windows/Native/README.md) 是 Windows x64 原生单文件版。运行 `TailBridge.exe` 并点击“安装插件”即可切换，保留默认设备和快捷键。多次拖放和快捷键发送按顺序排队。
- **Android 接收文件：** Taildrop 文件默认存到 `Download/Tailscale`。在 **系统 → 接收文件夹** 中更换或打开目录。Download/Taildrop 是投递暂存目录，不能用作接收目录。接收通知可打开文件或目录。
- **Android 发送文本：** 在 **发送** 页选中一台在线 Windows 电脑，粘贴或输入文本，再点 **发送文本**。Windows 助手静默写入收到的文本，不弹通知，只在你明确发起发送时读取剪贴板。
- **Windows 发送：** 打开 Windows 版 TailBridge 并点 **安装插件**。按可自定义的全局快捷键 **Ctrl+Shift+C** 发送剪贴板中的文本、图片、文件或文件夹，也能拖放文件、文件夹或选中的文本到官方 Tailscale 托盘图标。快捷键只读剪贴板，不读选区、不改写剪贴板；直接发给在线的 **默认发送设备**，不预览也不要求确认。未设默认设备或设备不可用时不发送、不弹设备列表。设置里的手动发送和托盘拖放保持不变。截图以 PNG 发送，文件夹自动打包为 ZIP。请同时更新两端，详见 [Windows 剪贴板安装及隐私说明](desktop/windows/Native/README.md)和[独立的 PowerShell 文件传输工具](desktop/windows/scripts/README.md)。

**后台文本收发：** Windows → Android 的文本由 Root 模块收取、解密并写入手机剪贴板，TailBridge APK 被强行停止后仍可接收。手机 → Windows 仍在 APK 里点击发送；看到「文本已入队」后可强行停止 APK，模块会继续处理。主用户重启后首次解锁即可，之后锁屏或熄屏仍直接写入。为刷新输入法历史，Root 进程仅在内存中保留最新一条锁屏文本，最长 120 秒。解锁后仅在原标记仍匹配且授权有效时刷新一次。收到的文本会覆盖原剪贴板。任务和会话密钥仅在内存中保存。未配置配对时沿用 TBCLIP2，显式配对会启用 [TBCLIP3](docs/TBCLIP3.md)，仅接受配对设备的文本。设备身份凭据保存在本机受限目录。

### 自定义绕行规则管理

打开 **绕行 → 添加规则**，填写目标地址、出口接口、可选的本机 IPv4 网段、协议和目标端口。点 **保存并应用** 会立即更新规则。每条规则都可编辑、停用或删除；总开关暂停全部规则，但保留每条规则原来的开关状态。请使用配套版本的模块和应用。

配置保存在 `/data/adb/tailscale/bypass.conf`。首行写 `paused` 表示暂停所有规则；规则行以 `off ` 开头表示停用该条；未标注的已有规则默认启用。示例：

```text
100.100.100.100/32 wlan0@10.252.0.0/15 tcp 80,443,801
192.168.1.0/24 wlan0 tcp 443
100.80.0.0/16 tun0 udp 5353
```

- `@` 后面匹配的是接口的本机地址范围，不是 Wi-Fi 名称。请按实际情况替换接口和网段。匹配的流量会离开 Tailscale 隧道，仅在可信网络中使用。[Quad100](https://tailscale.com/docs/reference/quad100) 的 TCP/UDP 53 端口仍保留给 DNS。第一条示例生效时，80 端口会访问校园网认证页，而不是本机管理页。
- 只支持本机主动发起的 IPv4 TCP/UDP 连接。配置最多 4096 字节、32 个端口选择条件。同一协议和端口的目标网段不能重叠。内核须支持按端口选路，且 Android 须为目标接口提供可用路由表。其他 VPN 的限制仍然适用。
- 接口断开或地址不再匹配时，对应规则停止生效，但保留配置。监控服务约每 30 秒同步一次；重新保存规则可立即刷新。使用 Root 运行以下命令查看配置和已安装的规则：

```sh
/data/adb/tailscale/bin/ts-bypass show
```

部分 Android 版本的 `ip rule` 不会显示端口。目标网段与 Tailscale 地址段重叠时，可检查实际连接及 `iptables -nvxL ts-input` 中的 `tb-bypass-v1` 计数。

### 连接与健康检查

设备列表仅对活跃连接显示直连、DERP 或设备中继。系统页列出实际 IPv4 / IPv6 UDP 端口。默认请求 41641，被占用时改用自动分配。可用 Root 将单个十进制端口写入 /data/adb/tailscale/udp.port 并重启守护进程，0 表示随机分配。覆盖安装保留此文件。

监控约每 30 秒检查进程和接口地址，正常时每 90 秒检查 LocalAPI、tailscale0 和有在线对端的地址族所需的表 52 路由与策略规则。地址变化时提前检查，异常时每 30 秒复查。连续 3 次异常才尝试重启，随后冷却约 10 分钟。离线和等待登录不会触发这种重启。

普通文件和剪贴板共用目录监听。文件关闭或重命名后触发接收，默认每 45 秒补扫并调用一次兼容拉取。系统页的「本地诊断」按需读取网络健康、接收模式、剪贴板进程和配置，不发起外网探测。

可选配置文件为 `/data/adb/tailscale/runtime.conf`，由 Root 写入，建议权限 0600。覆盖升级保留，重启手机后所有进程读取新值。每行一个 `键=值`，不加引号或空格，无效项忽略。以下为默认值，接收间隔可设 1–60 秒，健康检查周期为 1–4 个 30 秒，自动更新开关为 true 或 false，更新间隔为 1–168 小时。

```ini
TS_RECEIVE_INTERVAL=45
TS_HEALTH_CYCLES=3
TS_UPDATE_AUTO=true
TS_UPDATE_INTERVAL_HOURS=24
```

检查更新和安装均使用本仓库发布清单。未发布时停止重试，不再查询二进制内置的其他更新源。手动回滚要求本机已有上一次更新的核心备份。

### 无线调试

**系统 → 无线调试** 会在 TCP 5555 端口开启 ADB。先在 Android 开发者选项中启用 USB 调试，再执行 TailBridge 显示的 `adb connect` 命令。能连到该端口、且持有已授权 ADB 密钥的一方可以控制手机。断开连接或重启后端口仍然开放，用完请在 TailBridge 中关闭。

## 排查问题

| 现象 | 检查方法 |
| --- | --- |
| TailBridge 提示没有 Root 权限，或守护进程无法启动 | 在 Root 管理器中授权并确认模块已启用。刚刷入时先重启，再运行下方命令检查状态和日志。 |
| 模块说明显示接收服务已停止 | 守护进程在运行，但没有接收服务取走文件。监控会在下轮检查时尝试重启接收服务。 |
| 提示发送成功但没有收到文件 | 检查目标设备和接收目录。在 Android 上查看 `/data/adb/tailscale/run/runs.log`。 |

在 Android 的 Root 终端运行：

```sh
/data/adb/tailscale/scripts/tailscaled.service status
/data/adb/tailscale/scripts/tailscaled.service log daemon
/data/adb/tailscale/scripts/tailscaled.update status
```

另见[已知问题](docs/ISSUES.md)和[更新记录](docs/CHANGELOG.md)。

## 从源码构建

[开发指南](docs/DEVELOPMENT.md)列出了源码目录和测试命令。以下命令均从仓库根目录运行。

仓库内的发布流水线使用 Ubuntu 作为构建环境，这与支持 Linux 桌面端无关。

### 在 Windows 上打包

准备好 Windows 构建依赖后，在仓库根目录打开 PowerShell 并运行：

```powershell
.\tools\windows\package.cmd android
```

它可以签名 APK，并生成精简版和完整版模块 ZIP，不需要 WSL。重新克隆仓库会带上打包脚本，但不会带上本机 SDK、缓存的二进制文件或签名密钥。环境配置见 [Windows 打包指南](tools/windows/README.md)。

### 在 Linux 上使用预编译守护进程打包模块

在 Linux 上准备 Bash、用于编译[绕行工具](android/bypass/go.mod)的 Go 1.22 或更高版本、JDK 17、Android SDK Platform 34 和 Build Tools 34.0.0，以及 `zip` 和 `unzip`。将 `ANDROID_SDK_ROOT` 指向本机 Android SDK。APK 直接使用 Android SDK 工具构建，不需要 Gradle。

1. 按[本分支的 Android 守护进程发布清单](https://raw.githubusercontent.com/AISYLE5/tailscaled-reborn/main/tailscale-latest.json)找到对应标签的 arm64 压缩包，核对发布页给出的 SHA-256 校验值，解出 `tailscaled` 并放到 `build/seed-bin/tailscaled-arm64`。
2. 从同一个 Android 预发布版本下载并校验 `jq-aarch64-linux-android`，另存为 `build/seed-bin/jq-arm64`。
3. 执行：

```sh
./tools/build-module.sh --full
```

打包脚本会重新构建 TailBridge，并检查其版本与 [`module.prop`](android/module/module.prop) 是否一致。ZIP 输出到 `dist/`，APK 输出到 `android/app/build/TailBridge.apk`。升级需要沿用同一把签名密钥：本地构建请备份 `android/app/keystore/tailbridge.jks`，GitHub Actions 发版请配置 `TAILBRIDGE_KEYSTORE_B64`。不要提交密钥。

### 从 Tailscale 源码重建 Android 守护进程

使用所选 Tailscale 标签要求的 Go 版本。[`tools/daemon/go.mod`](tools/daemon/go.mod) 单独记录了守护进程的 CI 工具链版本，与模块打包所需版本不同。将 `TAILSCALE_TAG` 设为要构建的官方源码标签，然后执行：

```sh
./tools/daemon/build-binaries.sh "$TAILSCALE_TAG"
```

脚本在上游源码上应用 [Android 移植补丁](tools/daemon/)，并将 arm64 压缩包和校验值输出到 `dist/`。构建 arm64 不需要 Android NDK。打包模块时，可用构建出来的 `tailscaled` 替换预编译版本。

## 致谢与许可

感谢 [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)、[anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled)、[kxxt](https://github.com/kxxt) 的 Android 移植，以及 [Tailscale 项目](https://github.com/tailscale/tailscale)。也感谢 Magisk 与 libsu、KernelSU、jq 和 [Outfit 字体](android/app/OFL-Outfit.txt)的维护者。

本独立项目与 Tailscale Inc. 无关联。Tailscale 是 Tailscale Inc. 的商标。本项目采用 [BSD 3-Clause 许可](LICENSE)；随包组件的许可见[第三方声明](docs/THIRD-PARTY-NOTICES.md)。
