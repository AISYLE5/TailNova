# Tailscaled Reborn 简体中文版

[English](README.md) | 简体中文

在已取得 Root 权限的 Android 手机上运行 Tailscale 守护进程。配套应用 TailBridge 通过 Root 管理服务、收发文件和配置 DNS。应用及模块提示跟随系统语言，简体中文以外的环境使用英文。上游命令、原始日志和部分外部错误会保留原文。

## 安装与升级

需要 Android 8.0 或更高版本、arm64 设备，以及 Magisk 20.4+ 或 KernelSU（版本代码至少 10670）。仅安装 APK 无法启动守护进程。

1. 从本地构建目录 `dist/` 或[汉化版发布页](https://github.com/AISYLE5/tailscaled-reborn/releases)取得文件名以 `-full.zip` 结尾的完整包。首次发布前请使用本地文件。完整包内已包含 TailBridge、tailscaled 和 jq，安装无需联网。
2. 在 Magisk 或 KernelSU 的“模块”页选择从本地安装，选中 ZIP，完成后重启。请勿在 Recovery 中刷入。
3. 打开 TailBridge 并在 Root 管理器中授权。Android 13 及以上如需接收文件通知，请允许通知权限。
4. 在“系统”中开启“运行 tailscaled”，点按“登录”，在浏览器中完成认证后返回应用。

**升级时直接覆盖刷入模块。** 卸载模块可能丢失登录状态。由原版迁移时，原应用与汉化 APK 的签名可能不同。覆盖安装失败时，模块会保留已有应用。请先记下接收目录及偏好，确认可重新获取 DNS 令牌，再自行决定是否仅卸载旧的 TailBridge 并安装新 APK。卸载应用会清除其私有数据，需要重新授权和配置令牌。没有单独 APK 时，可从 ZIP 中取出 `app/TailBridge.apk`。

Root 管理器从 [AISYLE5 的更新清单](https://raw.githubusercontent.com/AISYLE5/tailscaled-reborn/main/update.json)检查模块更新。发布对应版本后下载链接才会生效。应用内“检查更新”单独更新守护进程，继续使用 [paras-moharle 的 Android 构建](https://github.com/paras-moharle/tailscaled-reborn/releases)。更新后健康检查失败会尝试回滚。进程监控会重启意外退出的守护进程。

## 使用 TailBridge

- **发送**　勾选一台或多台在线设备，选择文件后发送。也可以在其他应用中分享文件给 TailBridge。传输窗口显示进度和送达结果。
- **接收**　从另一台设备通过 Taildrop 发送到本机。默认目录为 `Download/Tailscale`，可在“系统”中更换或打开接收文件夹。点按接收通知可打开文件或目录。
- **设置**　管理本机 DNS、路由、阻止入站连接、Tailscale SSH、Web 客户端、设备名称和子网路由。发布多个网段时用英文逗号分隔 CIDR。可切换主题、动态配色和纯黑模式。
- **系统**　查看本机地址、中继、进程监控及版本，控制守护进程，登录或退出，检查更新和回滚。长按顶部版本信息可查看日志。

### 剪贴板互联

Windows 端打开 `TailBridge.exe`，点“安装插件”。安装后可右击桌面或文件夹空白处，通过 TailBridge 发送剪贴板到选定手机，也可以把文件或选中的文本拖到官方 Tailscale 托盘图标上松手，再在设备窗口点“发送”。在管理窗口的“默认发送设备”中选定一台手机后，拖放和右键发送会直接发往该设备，不再弹窗。电脑只在明确发送时读取剪贴板；接收手机文本时静默写入，不弹完成提示或通知。手机也可在“发送”页选中在线电脑，在“剪贴板”区域点“粘贴”或输入文本，再点“发送文本”。请同时更新两端，详见[安装与隐私说明](desktop/windows/Clipboard/README.md)。

### 自定义绕行规则管理

打开 **设置 → 连接 → 自定义绕行规则管理**，点 **添加规则**，填写目标地址、出口接口、可选的本机网段、协议和目标端口，点 **保存并应用**。每条规则可单独启停。关闭总开关会暂停全部绕行，再次打开时保留原有的单条开关状态。点规则进入编辑页，可在底部删除并确认。删除最后一条即可关闭绕行。旧配置默认启用。开关需要配套的新版模块和应用。

配置首行单独写入 `paused` 表示暂停全部规则。行首加 `off ` 表示单条停用。停用规则仍会保留和校验，端口不会占用生效中的路由。

例如，校园网认证可填目标地址 100.100.100.100/32、接口 wlan0、协议 TCP、端口 80,443,801。本机网段按当前网络填写。下面是配置文件中的等效示例及其他用途。

```text
100.100.100.100/32 wlan0@10.252.0.0/15 tcp 80,443,801
192.168.1.0/24 wlan0 tcp 443
100.80.0.0/16 tun0 udp 5353
```

- `@10.252.0.0/15` 限定接口的本机 IPv4 地址范围，不能识别 Wi-Fi 名称。省略它会在任何匹配的网络上生效。示例中的网段和接口请按实际情况替换。匹配的流量会离开 Tailscale 隧道，仅对可信网络配置。
- 只处理本机发起的 IPv4 TCP/UDP 连接。最多 32 个端口选择条件，配置上限 4096 字节。同一协议和端口不能指定重叠网段。保留 [Quad100](https://tailscale.com/docs/reference/quad100) 的 TCP 和 UDP 53。校园网规则生效时，同地址的 TCP 80 会访问校园网，无法用于本机管理页。
- 需要内核支持按端口选路，且 Android netd 为目标接口维护独立路由表。其他 VPN 必须提供可用的接口和路由，仍受系统或 VPN 自身限制。若出口断开或网段不匹配，保留配置并撤销对应绕行，流量恢复原有路由。后台每轮约 30 秒检查一次，切换网络后可能短暂沿用原规则。重新保存规则可立即刷新。
- 配置保存在 `/data/adb/tailscale/bypass.conf`。用 Root 执行 `/data/adb/tailscale/bin/ts-bypass show` 查看配置及已安装的端口规则数，`sync` 立即同步。优先级 12400 的本机路由通过 Netlink 安装，部分 Android 的 `ip rule` 会省略端口，普通 `ip route get` 也不含端口。应检查实际连接和 `iptables -nvxL ts-input` 中带 `tb-bypass-v1` 的计数。仅为与 CGNAT 重叠的目标添加例外，匹配入接口、来源、协议、源端口及已建立连接的回复方向，返回系统 INPUT 链继续检查。

### DNS

仅设置本机是否接受网络 DNS 时无需令牌。若要管理整个 Tailscale 网络的全局 DNS 服务器、搜索域和 MagicDNS，请进入管理控制台的 Settings → Keys → Generate access token，将 API 访问令牌粘贴到 DNS 页并连接。可快速选择常用服务商，使用 NextDNS 时还需填写配置 ID。

令牌用本机 Android 密钥库中的密钥加密。请设置较短有效期，用完后在控制台撤销。“断开管理连接”仅清除本机保存的令牌，不会撤销远端令牌或还原网络设置。

### 无线调试

“系统”中的无线调试会开启 TCP 5555 端口。请仅在可信网络中临时使用，持有已授权 ADB 密钥的人可能控制本机。在电脑上执行应用显示的 `adb connect` 命令，完成后立即关闭开关。断开电脑连接不会自动关闭端口。

### 桌面互传

Linux 的 GNOME 文件管理器可通过 Send via Taildrop 菜单发送，文件夹会打包成 ZIP。参见[桌面接收器说明](README.md#on-a-desktop)、[Nautilus 扩展](README.md#nautilus-extension)和 [Windows 指南](desktop/windows/README-WINDOWS.md)。桌面工具沿用英文。

## 排查问题

在手机的 Root 终端中按需执行以下命令。

```sh
tailscaled.service help all
tailscaled.service status
tailscaled.service log daemon
tailscaled.update status
```

- **需要 Root 权限**　检查超级用户授权，然后返回应用自动重试。
- **模块无响应**　检查模块是否启用并已重启。若仍失败，覆盖刷入完整包。
- **没有在线设备**　确认双方均已登录同一网络，且目标设备在线。接收失败时检查接收服务和存储目录。
- **更新失败**　检查网络及发布源可用性。守护进程升级后异常可在“系统”尝试回滚。另见[已知问题](ISSUES.md)。

## 从源码构建

在 Linux 上准备 Go 1.22 或更新版本、JDK 17、Android SDK Platform 34、Build Tools 34.0.0、Bash、zip 和 unzip，设置 `ANDROID_SDK_ROOT`。项目直接使用 aapt2、javac、d8、zipalign 和 apksigner。

从 [Android v1.106.6 发布页](https://github.com/paras-moharle/tailscaled-reborn/releases/tag/v1.106.6-android)取得 arm64 压缩包，核对 SHA256SUMS 后将其中的 tailscaled 放到 `builder/seed-bin/tailscaled-arm64`。将 [jq 的 aarch64 Android 版本](https://github.com/theshoqanebi/jq-build-for-android/releases/tag/v1.6) 放到 `builder/seed-bin/jq-arm64`。确保 `tailscale/bin` 没有旧二进制文件。使用独立的干净构建目录执行以下命令。

```sh
./builder/build-module.sh --full
```

APK 位于 `share-app/build/TailBridge.apk`，模块包位于 `dist/`。保管好首次生成的 `share-app/keystore/tailbridge.jks`，后续构建复用同一密钥。不要提交密钥。发布构建需配置同一签名，否则无法覆盖已安装的应用。

## 致谢

基于 [paras-moharle 的 Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn)、anasfanani 的 Magisk-Tailscaled、kxxt 的 Android 移植及 Tailscale 上游项目。Tailscale 是 Tailscale Inc. 的商标，本项目与该公司无关联。详见 [许可证](LICENSE) 和 [第三方声明](THIRD-PARTY-NOTICES.md)。
