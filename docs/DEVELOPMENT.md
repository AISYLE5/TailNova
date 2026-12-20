# 开发指南

[架构评估与性能基线](ARCHITECTURE.md)记录了 Android、Root 模块、Windows 和网络核心的选型建议、测量方法与迁移条件。

## 构建

| 目标 | 仓库根目录执行 |
| --- | --- |
| [Windows 全量打包](../tools/windows/README.md) | `.\tools\windows\package.cmd all`，仅打包 Android 用 `android` |
| Linux 构建完整模块 | `./tools/build-module.sh --full` |
| [ARM64 守护进程](../tools/daemon/go.mod) | `./tools/daemon/build-binaries.sh "$TAILSCALE_TAG"` |

Linux 打包依赖 Bash、Go 1.26+、JDK 17、Android SDK Platform 34、Build Tools 34.0.0、zip 和 unzip。`ANDROID_SDK_ROOT` 指向 SDK。守护进程单独使用上游标签要求的 Go 版本，`TAILSCALE_TAG` 指定官方标签，构建脚本应用 [Android 移植补丁](../tools/daemon/)。

两套打包脚本共用 [module-files.txt](../tools/module-files.txt)，路径相对 [android/module](../android/module/)。完整包默认读取 `build/seed-bin/{tailscaled-arm64,jq-arm64}`，精简包安装时按 [tailscale-latest.json](../tailscale-latest.json) 下载并校验。更新源处于 `unpublished` 状态时，请使用完整包进行离线安装。

从同一 Android 预发布版取 ARM64 压缩包和 `jq-aarch64-linux-android`，核对 SHA256SUMS，解出 `tailscaled` 并按上述路径放置两个文件。ZIP 输出到 `dist/`。Linux 构建的 APK 位于 `android/app/build/TailBridge.apk`。本地签名密钥 `android/app/keystore/tailbridge.jks` 需备份，禁止入库。

Android 的 `src/main/java` 编入 APK，`src/module/java` 编入 Root 使用的 `bridge.dex`。两边各自编译 `src/shared/java` 下的本地请求格式。修改请求格式时需同步安装 APK 和模块。

## 模块配置

Root 配置目录为 `/data/adb/tailscale/`，覆盖升级保留。

- `udp.port`：单个十进制 UDP 端口，默认请求 41641，冲突时自动分配。设为 0 自动分配，重启守护进程生效。
- `runtime.conf`：建议权限 0600，每行一个 `键=值`，无空格和引号。无效项忽略，重启设备后所有进程读取新值。
- `bypass.conf`：每行如 `192.168.1.0/24 wlan0@192.168.1.0/24 tcp 443`。`@` 后为可选的本机地址范围。首行 `paused` 暂停全部，规则前缀 `off ` 停用单条。最多 4096 字节、32 个端口条件，同协议同端口的目标网段不可重叠。Quad100 的 TCP/UDP 53 保留给 DNS。

| runtime.conf | 默认值 | 范围 |
| --- | --- | --- |
| `TS_RECEIVE_INTERVAL` | 45 | 1–60 秒，目录补扫间隔，空队列跳过 CLI 拉取 |
| `TS_HEALTH_CYCLES` | 3 | 1–4 个 30 秒周期 |
| `TS_UPDATE_AUTO` | true | true / false |
| `TS_UPDATE_INTERVAL_HOURS` | 24 | 1–168 小时 |

## 剪贴板直传

Windows 托盘进程与 Android Root 服务在各自 Tailscale IPv4 地址上监听 TCP 43821。Android 套接字绑定 `tailscale0`，Windows 使用 `Tailscale` 网卡的接口索引。未登录、接口不可用、Windows 锁屏或 Android 主用户首次解锁前均无法正常互传。Android 复用模块的网络检查，在接口地址或索引变化时重启监听。Windows 通过系统地址变更通知重新绑定。

每次发送选择一个在线目标，可以切换同账号的多台设备。收件端根据真实连接源地址和本机 Tailscale 状态核对账号、节点、平台、在线状态及地址，写入前再次确认。Windows 优先通过受保护命名管道查询 LocalAPI，读取失败时在剩余时限内回退到官方 CLI。Android 仍使用 `tailscale status --json`。只接受 Windows 与 Android 之间的同账号、无设备标签节点。默认发送目标不限制接收来源。

**信任范围**　文本依赖 Tailscale 隧道保护，没有独立应用层加密或配对。能访问端口的同账号对端上的程序可以发起写入。请用 Tailscale 访问策略和防火墙限制双方设备与端口，避免将端口转发到其他网络。文件、文件夹和图片仍通过 Taildrop 发送。

[Android](../android/app/src/module/java/com/paras/tailbridge/ClipHttp.java) 与 [Windows](../desktop/windows/Native/receiver.cpp) 使用一次连接一次 HTTP PUT，路径为 `/clipboard/<目标UserID>:<目标NodeID>`。仅接受固定请求头、明确长度和 1–262144 字节的 UTF-8 纯文本，拒绝 NUL。发送端收到 `100 Continue` 才发送正文。Windows 设置系统剪贴板成功后返回 `204 No Content`，Android 完成系统写入调用后返回 `202 Accepted`，无法确认每个输入法已经读取。超时或断开后不自动重发。

Android 锁屏写入后，[解锁刷新](../android/app/src/module/java/com/paras/tailbridge/ClipRefresh.java)最多保留最新一条 120 秒。复核网络权限和原剪贴板标记后最多重写一次。系统检查与写入并非原子操作，可能覆盖并发复制的内容。

## 运行测试

| 范围 | 命令 |
| --- | --- |
| Android、模块、HTTP 传输 | `sh tests/android.sh`、`sh tests/module.sh` |
| Linux CI | `go -C android/bypass test ./...` |
| Windows 互操作 | `.\tests\clipboard\test.ps1` |
| 状态、路由与更新源模拟，需 jq | `sh tests/android-network.sh` |
| Linux 文件接收 | `bash tests/linux-receiver.sh` |

真机验证需覆盖设备重启、切换账号、隧道重建、锁屏与解锁、端口被阻止，以及大文本和文件同时传输。核对收到的实际文本和发件端结果。
