# 开发指南

## 构建

| 目标 | 仓库根目录执行 |
| --- | --- |
| [Windows 全量打包](../tools/windows/README.md) | `.\tools\windows\package.cmd all`，仅打包 Android 用 `android` |
| Linux 构建完整模块 | `./tools/build-module.sh --full` |
| [ARM64 守护进程](../tools/daemon/go.mod) | `./tools/daemon/build-binaries.sh "$TAILSCALE_TAG"` |

Linux 打包依赖 Bash、Go 1.26+、JDK 17、Android SDK Platform 34、Build Tools 34.0.0、zip 和 unzip。`ANDROID_SDK_ROOT` 指向 SDK。守护进程单独使用上游标签要求的 Go 版本，`TAILSCALE_TAG` 指定官方标签，构建脚本应用 [Android 移植补丁](../tools/daemon/)。

两套打包脚本共用 [module-files.txt](../tools/module-files.txt)，路径相对 [android/module](../android/module/)。完整包默认读取 `build/seed-bin/{tailscaled-arm64,jq-arm64}`，精简包安装时按 [tailscale-latest.json](../tailscale-latest.json) 下载并校验。

从同一 Android 预发布版取 ARM64 压缩包和 `jq-aarch64-linux-android`，核对 SHA256SUMS，解出 `tailscaled` 并按上述路径放置两个文件。ZIP 输出到 `dist/`。Linux 构建的 APK 位于 `android/app/build/TailBridge.apk`。本地签名密钥 `android/app/keystore/tailbridge.jks` 需备份，禁止入库。

## 模块配置

Root 配置目录为 `/data/adb/tailscale/`，覆盖升级保留。

- `udp.port`：单个十进制 UDP 端口，默认请求 41641，冲突时自动分配。设为 0 自动分配，重启守护进程生效。
- `runtime.conf`：建议权限 0600，每行一个 `键=值`，无空格和引号。无效项忽略，重启设备后所有进程读取新值。
- `bypass.conf`：每行如 `192.168.1.0/24 wlan0@192.168.1.0/24 tcp 443`。`@` 后为可选的本机地址范围。首行 `paused` 暂停全部，规则前缀 `off ` 停用单条。最多 4096 字节、32 个端口条件，同协议同端口的目标网段不可重叠。Quad100 的 TCP/UDP 53 保留给 DNS。

| runtime.conf | 默认值 | 范围 |
| --- | --- | --- |
| `TS_RECEIVE_INTERVAL` | 45 | 1–60 秒 |
| `TS_HEALTH_CYCLES` | 3 | 1–4 个 30 秒周期 |
| `TS_UPDATE_AUTO` | true | true / false |
| `TS_UPDATE_INTERVAL_HOURS` | 24 | 1–168 小时 |

## TBCLIP3

[会话引擎](../clipboard/engine.go)仅处理配对设备间的文本。默认 TBCLIP2，每个实例只绑定一个对端。身份以本机配置和 Tailscale 状态为准，不能信任投递文件或来源 IP。

### 配对与撤销

| 平台 | 可执行文件 | 配置目录 |
| --- | --- | --- |
| Android | `/data/adb/tailscale/bin/tbclip3` | `/data/adb/tailscale/tbclip3`，Root、`0700` |
| Windows | 将 `build/native/tbclip3.exe` 复制到配置目录 | `%LOCALAPPDATA%\TailBridge\TBCLIP3`，仅当前用户和 SYSTEM 可访问 |

1. 两端分别执行 `tbclip3 init <配置目录>`，已有凭据用 `tbclip3 public <配置目录>`。只交换公钥，禁止共享 `identity`。
2. 用 `tailscale status --json` 核对同账号下的 `Self.UserID`、`Self.ID` 和对应 `Peer`。通过独立可信渠道核对双方身份和完整 X25519 公钥。
3. 两端各写一份 `peer`，本端在前，单行 ASCII、无 BOM。重启两端接收进程。换账号或重新注册节点后重新核对。

```text
<本端UserID>:<本端NodeID> <对端UserID>:<对端NodeID> <对端公钥，64位小写十六进制>
```

存在 `peer` 即禁用 TBCLIP2。撤销时将内容改为 `disabled` 并重启。恢复 TBCLIP2 须停接收进程、移走并妥善保管配置目录、再重启，接收范围扩大到同账号在线设备。

### 帧与会话

```text
TBCLIP3|类型|会话ID|消息ID|序号|Unix毫秒|发送方|接收方|标准带填充Base64
```

- 文件名 `TBCLIP3-<随机ID>.tbclip`。ID 为 32 位小写十六进制，帧为单行 ASCII，无换行，最多 350000 字节。时间窗为 −120 至 +15 秒。
- `Noise_KK_25519_AESGCM_SHA256`。双向独立握手，限时 30 秒。`HELLO/KEY` 序号为 0，HELLO 头作 prologue，各自完整头部作认证负载。
- `DATA/ACK` 分用两把 Split 密钥，序号从 1 起作 nonce，头部含末尾分隔符，作 AAD。会话仅驻内存，重启、满 24 小时或单向 10000 条后重新握手。
- 文本为 1–262144 字节 UTF-8，禁止 NUL。每方向仅一条在途 DATA。相同 DATA 重传复用最近的 ACK 密文，旧序号不覆盖，认证失败静默丢弃。

### 接收与回执

- [Android](../android/app/src/main/java/com/paras/tailbridge/ClipSession.java) 写入调用成功返回 `UNVERIFIED`，需核对实际内容。[Windows](../desktop/windows/Native/session.cpp) 成功设置 `CF_UNICODETEXT` 后返回 `WRITTEN`。其余回执为 `REJECTED`、`EXPIRED`。
- 主用户首次解锁后可锁屏写入。[解锁刷新](../android/app/src/main/java/com/paras/tailbridge/ClipRefresh.java)仅保留最新一条，最长 120 秒且不超过消息期限。复核授权和标记后最多重写一次。检查与写入非原子，可能覆盖并发复制的内容。
- 单端重启后旧会话可能超时。超时不自动重发，先核对目标剪贴板，下次主动发送重新握手。

## 运行测试

| 范围 | 命令 |
| --- | --- |
| Android、模块、接收分派 | `sh tests/android.sh`、`sh tests/module.sh`、`sh tests/clipboard/receive.sh` |
| Linux CI | `go -C clipboard test -race ./...`、`go -C android/bypass test ./...` |
| Windows 互操作 | `.\tests\clipboard\test.ps1` |
| Android 真机，Bash + Root | `adb shell su -c sh < tests/android-network.sh` |

真机重点验证漏掉目录事件、冷启动及接收繁忙时能否在 30 秒内完成握手。分别测量首次握手和会话复用的回执延迟，独立核对写入结果。

## 版本与发布

- 模块与 APK 共用 [module.prop](../android/module/module.prop)。[版本码](../.github/tools/version-bump.sh)格式为 `%02d%02d00%02d`，依次传入主、次、补丁版本。Windows 版本另改 [native.rc](../desktop/windows/Native/native.rc)。
- [守护进程发布](../.github/workflows/build-android.yml)先生成 ARM64 依赖、校验清单和下载地址。[模块发布](../.github/workflows/release.yml)依赖这些产物及 `TAILBRIDGE_KEYSTORE_B64`，须沿用原 APK 签名。版本已确定时选 `bump=none`。仅稳定版在附件上传成功后更新 [update.json](../update.json)。
