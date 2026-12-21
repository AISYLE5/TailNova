# 开发指南

[安装与升级](../README.md#安装与升级) · [架构与性能验证](ARCHITECTURE.md) · [Windows 打包](../tools/windows/README.md) · [运行检查](#运行检查) · [运行测试](#运行测试)

## 构建

在仓库根目录运行命令。构建完整模块时，先准备 ARM64 核心和 jq。**打包模块不会自动重编译网络核心**。

| 目标 | 命令 | 产物 |
| --- | --- | --- |
| Windows 全量打包 | `.\tools\windows\package.cmd all` | APK、精简模块、完整模块、Windows EXE 和校验清单 |
| Windows 仅打包 Android | `.\tools\windows\package.cmd android` | APK、精简模块和完整模块 |
| Linux 构建 APK | `./android/app/build.sh` | `android/app/build/TailNova.apk` |
| Linux 构建完整模块 | `./tools/build-module.sh --full` | `dist/*-full.zip` |
| Linux 构建 ARM64 核心 | `./tools/daemon/build-binaries.sh v1.106.6` | `dist/tailscale_1.106.6_arm64.tgz`、`SHA256SUMS` 和 `latest.json` |

### 环境与输入

- Linux 模块打包使用 Bash、JDK 17、Android SDK Platform 34、Build Tools 34.0.0、Android NDK r27d、zip 和 unzip。设置 `ANDROID_SDK_ROOT` 和 `ANDROID_NDK_HOME`。Windows 依赖见[本机依赖](../tools/windows/README.md#本机依赖)。
- [核心构建脚本](../tools/daemon/build-binaries.sh)以指定上游标签为输入。示例使用 1.106.6。脚本需要 Git、Python 3、上游标签要求的 Go 工具链及常用 Linux 构建工具。修改 [Go 桥接](../tools/daemon/bridge/)、[移植补丁](../tools/daemon/patches/android-core.patch)或核心内的绕行逻辑后，应重新构建核心。
- 两套打包工具共用 [module-files.txt](../tools/module-files.txt)。从自行构建的压缩包或已核验的 Android 发布包解出 `tailscaled`，放到 `build/seed-bin/tailscaled-arm64`。另行准备 `jq-aarch64-linux-android`，核对发布清单后放到 `build/seed-bin/jq-arm64`。单独运行核心构建脚本不会生成 jq。
- Linux 可用 `TS_SEED_DIR` 指定两个文件所在的目录。Windows 可用 `TS_ANDROID_CORE` 指定单个 ARM64 核心文件，jq 仍取自默认目录。精简包在安装时下载这两个文件，更新源未发布时使用完整包。

### APK 与模块接口

在 `android/app/` 下，`src/main/java` 编入 APK，`src/module/java` 编入模块的 `bridge.dex`。两边分别编译 `src/shared/java` 的请求格式。修改协议后同步安装 APK、模块和配套核心。

APK 默认使用 R8，设置 `TAILBRIDGE_R8=0` 可用 D8 做体积对照。升级沿用原签名，妥善备份 `android/app/keystore/tailbridge.jks`，禁止提交密钥。

Android 包名为 `com.paras.tailbridge`，模块 ID 为 `paras-tailscaled`。核心只提供 `TailNova-ABI-3` 和 `--tailnova-*` 参数。构建时使用 `TAILBRIDGE_*` 环境变量指定签名和工具选项。

## 运行检查

在手机 Root 终端执行以下只读命令。输出仅保留服务状态和计数，便于排查时避免公开设备名称与地址。

```sh
cd /data/adb/tailscale || exit 1
bin/tb-guard ping && echo "guard OK"
bin/tailscaled --tailnova-abi
bin/tb-guard health </dev/null
scripts/tailscaled.api status | bin/jq '{daemon, supervisor, backend, online: .self.online, peers: (.peers | length)}'
bin/tailscale status --json | bin/jq '{state: .BackendState, online: .Self.Online, warnings: (.Health | length)}'
scripts/tailscaled.api bypass | bin/jq '{ok, active, total}'
```

| 观察结果 | 含义与下一步 |
| --- | --- |
| `guard OK` | 原生监督进程响应正常。若未响应，检查模块启用状态、Root 权限和安装版本 |
| `TailNova-ABI-3` | 本地核心支持桥接协议。未返回时先检查核心是否启动，再确认完整包实际包含的核心版本 |
| `Running` 且 `online=true` | 核心报告本机在线。目标设备是否可达仍需单独验证 |
| `NoState` 或 `online=false` | 启动初期可能尚未同步。持续出现时检查登录状态、网络、DNS 和控制服务器连接 |
| `active` 小于 `total` | 当前生效的绕行规则少于配置总数，检查暂停状态、接口和地址条件 |

KernelSU 可能先将新模块放入 `modules_update`。安装后服务可以立即运行，新的开机脚本和系统挂载要在重启后复核。状态文件、备份和原始日志可能包含密钥或设备信息，请勿公开上传。

## 模块配置

Root 配置目录为 `/data/adb/tailscale/`。

- `udp.port`：单个十进制 UDP 端口，默认请求 41641，冲突时自动分配。设为 0 自动分配，重启守护进程生效。
- `runtime.conf`：建议权限 0600，每行一个 `键=值`，无空格和引号。无效项忽略，重启设备后所有进程读取新值。
- `bypass.conf`：每行如 `192.168.1.0/24 wlan0@192.168.1.0/24 tcp 443`。`@` 后为可选的本机地址范围。首行 `paused` 暂停全部，规则前缀 `off ` 停用单条。最多 4096 字节、32 个端口条件，同协议同端口的目标网段不可重叠。Quad100 的 TCP/UDP 53 保留给 DNS。

| runtime.conf | 默认值 | 范围 |
| --- | --- | --- |
| `TS_HEALTH_CYCLES` | 3 | 1–4 个 30 秒周期 |
| `TS_UPDATE_AUTO` | true | true / false |
| `TS_UPDATE_INTERVAL_HOURS` | 24 | 1–168 小时 |

健康检查同时补扫收件目录。更新清单须含正整数 `publishedAtEpoch`，并与仓库、版本、标签和 ARM64 资产名称匹配。网络错误时更新脚本释放锁，监督进程约一小时后重试。

## 剪贴板直传

Windows 托盘进程与 Android Root 服务在各自 Tailscale IPv4 地址上监听 TCP 43821。Android 套接字绑定 `tailscale0`，Windows 使用 `Tailscale` 网卡的接口索引。未登录、接口不可用、Windows 锁屏或 Android 主用户首次解锁前均无法正常互传。Android 订阅网络核心的接口变更事件，在接口地址或索引变化时重启监听。Windows 通过系统地址变更通知重新绑定。

每次发送选择一个在线目标，可以切换同账号的多台设备。收件端根据真实连接源地址和本机 Tailscale 状态核对账号、节点、平台、在线状态及地址，写入前再次确认。Windows 通过受保护命名管道查询 LocalAPI，读取失败时终止本次操作。Android 在核心内读取 LocalBackend 状态。只接受 Windows 与 Android 之间的同账号、无设备标签节点。默认发送目标不限制接收来源。

**信任范围**　文本依赖 Tailscale 隧道保护，没有独立应用层加密或配对。能访问端口的同账号对端上的程序可以发起写入。请用 Tailscale 访问策略和防火墙限制双方设备与端口，避免将端口转发到其他网络。文件、文件夹和图片仍通过 Taildrop 发送。

[Android 核心](../tools/daemon/bridge/clipboard_android.go) 与 [Windows](../desktop/windows/Native/receiver.cpp) 使用一次连接一次 HTTP PUT，路径为 `/clipboard/<目标UserID>:<目标NodeID>`。仅接受固定请求头、明确长度和 1–262144 字节的 UTF-8 纯文本，拒绝 NUL。发送端收到 `100 Continue` 才发送正文。Windows 设置系统剪贴板成功后返回 `204 No Content`，Android 完成系统写入调用后返回 `202 Accepted`，无法确认每个输入法已经读取。超时或断开后不自动重发。

Android 锁屏写入后，[解锁刷新](../android/app/src/module/java/com/paras/tailbridge/ClipRefresh.java)最多保留最新一条 120 秒。复核网络权限和原剪贴板标记后最多重写一次。系统检查与写入并非原子操作，可能覆盖并发复制的内容。

## 运行测试

| 范围 | 命令 |
| --- | --- |
| Android 和模块 | `sh tests/android.sh`、`sh tests/module.sh` |
| Go 桥接协议，工具链版本见 [go.mod](../tools/daemon/go.mod) | `go -C tools/daemon test -race ./bridge` |
| 原生监督进程，Linux 普通用户，需支持 C++20 的 g++ | `python3 tests/guard.py` |
| 绕行内核验证 | 在独立 Android 网络命名空间中运行 ARM64 Linux 测试程序，指定 `TB_NETNS=1` 和私有 `TB_TEST_DIR`。测试会校验与 PID 1 的网络命名空间不同 |
| 全新安装模拟 | 在仓库根目录执行 `bash tests/install.sh dist/TailNova-v1.0.0-full.zip`。使用隔离目录模拟 Android 命令，仅用于本地可信构建。 |
| 成品检查 | `python tests/package.py dist/TailNova-v1.0.0.zip dist/TailNova-v1.0.0-full.zip`，按实际版本替换文件名 |
| Windows 互操作 | `.\tests\clipboard\test.ps1` |
| 停机状态与更新源模拟，需 jq | `sh tests/android-network.sh` |
| Linux 文件接收 | `bash tests/linux-receiver.sh` |

真机验收方法和已完成范围见[性能验证](ARCHITECTURE.md#本地验证)。发布前需覆盖设备重启、切换账号、隧道重建、锁屏与解锁、端口被阻止，以及大文本和文件同时传输。核对收到的实际文本和发件端结果。
