# 开发指南

[安装](../README.md#安装) · [架构](ARCHITECTURE.md) · [本地打包](../tools/README.md) · [核心更新与发布](CORE-UPDATES.md) · [运行检查](#运行检查) · [运行测试](#运行测试)

## 构建

在仓库根目录运行命令。构建完整模块时，先准备 ARM64 核心。**打包模块不会自动重编译网络核心**。

| 目标 | 命令 | 产物 |
| --- | --- | --- |
| 当前平台全部产物 | `python tools/package.py all` | APK、精简模块、完整模块和校验清单；Windows 另含 amd64/arm64 两份 EXE，Linux 另含 amd64/arm64 两份 DEB |
| 仅 Android | `python tools/package.py android` | APK、精简模块、完整模块和校验清单 |
| 仅 APK | `python tools/package.py apk` | APK 和校验清单 |
| 仅 Windows 桌面端 | `python tools/package.py windows` | amd64 和 arm64 两份 EXE 及校验清单（仅 Windows） |
| 仅 Linux 桌面端 | `python tools/package.py linux` | amd64 和 arm64 两份 DEB 及校验清单（仅 Linux） |
| ARM64 核心（Linux 或 WSL） | `./tools/android/core/build-binaries.sh v1.106.7` | `dist/tailscale_1.106.7_arm64.tgz`、`SHA256SUMS` 和 `latest.json` |

Linux 桌面打包仅去除包内 GUI 和挂载助手副本的调试段，保留本地调试构建。各平台和聚合校验清单在成功出包后同步更新。`python tools/clean_build_cache.py` 预览过期的桌面核心、更新器缓存；确认没有其他构建正在运行后可添加 `--apply` 清理，保留当前和每目标上一版本以及不完整缓存，不触及 `dist` 或 `_history`。

Linux 桌面打包会检查归档本身：安装树中的公共目录须为 root 所有、权限为 0755，普通用户才能加载 Nautilus 扩展。安装验证应使用普通桌面用户检查右键菜单。若旧测试包已留下不可读的目录，覆盖安装同一版本可能保留旧权限；请在干净系统或快照上验证新包，不要递归修改系统目录权限。

### 环境与输入

- 本机打包依赖 Python 3.9+、JDK 17+、Git，以及 Android SDK Platform 34、Build Tools 34.0.0、Android NDK r27d；用 `ANDROID_SDK_ROOT`（或 `ANDROID_HOME`）和 `ANDROID_NDK_HOME` 指定 SDK/NDK 位置。Windows 构建桌面端还需 PowerShell 7、CMake 3.25+、Ninja、NSIS 和适配目标架构的 MinGW-w64（ARM64 使用 LLVM-MinGW）。Linux 桌面端需 CMake 3.20+、Ninja、pkg-config、GTK4 4.10+、libadwaita 1.4+、GLib/GIO 和 zlib 的开发包，以及 `dpkg-dev`（含 `dpkg-shlibdeps`）。详见[打包说明](../tools/README.md#本机依赖)和 [桌面端构建与测试](../desktop/README.md#构建与测试)。
- [核心构建脚本](../tools/android/core/build-binaries.sh)以指定上游标签为输入。示例使用 1.106.7（Android 当前更新清单版本，独立于桌面核心锁定版本）。脚本面向 Linux（或 WSL），需要 Git、Python 3、上游标签要求的 Go 工具链及常用 Linux 构建工具。修改 [Go 桥接](../tools/android/core/bridge/)、[移植补丁](../tools/android/core/patches/android-core.patch)或核心内的绕行逻辑后，应重新构建核心。
- 打包工具从 [module-files.txt](../tools/android/module-files.txt) 收集模块文件。同仓库的核心构建脚本会自动更新 `build/seed-bin/tailscaled-arm64`。若使用已核验的外部 Android 核心包，可解出 `tailscaled`，放到 `build/seed-bin/tailscaled-arm64`；也可用 `TS_ANDROID_CORE` 指定单个 ARM64 核心文件。精简包在安装时下载核心，更新源未发布时使用完整包。

### APK 与模块接口

在 `android/app/` 下，`src/main/java` 编入 APK，`src/module/java` 编入模块的 `bridge.dex`。两边分别编译 `src/shared/java` 的请求格式。修改协议后同步安装 APK、模块和配套核心。

APK 默认使用 R8，设置 `TAILNOVA_R8=0` 可用 D8 做体积对照。升级沿用原签名，妥善备份 `android/app/keystore/tailnova.jks`，禁止提交密钥。

Android 包名为 `com.aisyle.tailnova`，模块 ID 为 `tailnova`。核心只提供 `TailNova-ABI-4` 和 `--tailnova-*` 参数。构建时使用 `TAILNOVA_*` 环境变量指定签名和工具选项。

## 运行检查

在手机 Root 终端执行以下只读命令。

```sh
cd /data/adb/tailscale || exit 1
bin/tn-guard ping && echo "guard OK"
bin/tailscaled --tailnova-info
bin/tn-guard health </dev/null
bin/tn-guard api status
bin/tn-guard api bypass
```

| 观察结果 | 含义与下一步 |
| --- | --- |
| `guard OK` | 原生监督进程响应正常。若未响应，检查模块启用状态、Root 权限和安装版本 |
| `TailNova-ABI-4` | 本地核心支持桥接协议。未返回时先检查核心是否启动，再确认完整包实际包含的核心版本 |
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

健康检查同时补扫收件目录。更新清单须含正整数 `publishedAtEpoch`，并与仓库、版本、标签和 ARM64 资产名称匹配。网络错误时更新进程释放锁，监督进程约一小时后重试。

## 剪贴板直传

Windows 托盘进程、Linux 客户端与 Android Root 服务在各自 Tailscale IPv4 地址上监听 TCP 43821。Android 套接字绑定 `tailscale0`，Windows 使用 `TailNova` 网卡的接口索引，Linux 绑定 `tailnova0` 的 IPv4 地址并监听 netlink 地址事件。未登录、接口不可用、Windows/Linux 锁屏或 Android 主用户首次解锁前均无法正常互传。Android 订阅网络核心的接口变更事件，在接口地址或索引变化时重启监听。Windows 通过系统地址变更通知重新绑定，Linux 在 `tailnova0` 地址或索引变化时重绑监听。

每次发送选择一个在线目标，可以切换同账号的多台设备。收件端根据真实连接源地址和本机 Tailscale 状态核对账号、节点、平台、在线状态及地址，写入前再次确认。Windows 通过受保护命名管道查询 LocalAPI，读取失败时终止本次操作；Linux 通过官方 LocalAPI Unix 套接字查询；Android 在核心内读取 LocalBackend 状态。桌面客户端接受同账号、无标签的在线 Windows、Linux 和 Android 节点，包括同系统的另一台电脑。Android 端接受 Windows 和 Linux 节点。默认发送目标不限制接收来源。

**信任范围**　文本依赖 Tailscale 隧道保护，没有独立应用层加密或配对。能访问端口的同账号对端上的程序可以发起写入。请用 Tailscale 访问策略和防火墙限制双方设备与端口，避免将端口转发到其他网络。文件、文件夹和图片仍通过 Taildrop 发送。

[Android 核心](../tools/android/core/bridge/clipboard_android.go)、[Windows 和 Linux 共享的传输层](../desktop/common/protocol.cpp) 使用一次连接一次 HTTP PUT，路径为 `/clipboard/<目标UserID>:<目标NodeID>`。仅接受固定请求头、明确长度和 1–262144 字节的 UTF-8 纯文本，拒绝 NUL。发送端收到 `100 Continue` 才发送正文。Windows/Linux 设置桌面剪贴板成功后返回 `204 No Content`，Android 完成系统写入调用后返回 `202 Accepted`，无法确认每个输入法已经读取。超时或断开后不自动重发。

Android 锁屏写入后，[解锁刷新](../android/app/src/module/java/com/aisyle/tailnova/ClipRefresh.java)最多保留最新一条 120 秒。复核网络权限和原剪贴板标记后最多重写一次。系统检查与写入并非原子操作，可能覆盖并发复制的内容。

## 运行测试

两端原生测试脚本都会运行 [desktop-transfer](../tests/desktop-transfer.cpp)。它使用两个回环地址、模拟的 LocalAPI 状态和内存剪贴板，验证 256 KiB UTF-8 正文与桌面写入回执。单独运行时可分别使用 `--receive` 和 `--send`，在两台测试机之间转发回环地址 `127.0.0.2:43821`。文件测试使用模拟 LocalAPI（含长等待、流式上传、接收、取消和身份校验），并由独立 ZIP 解码器检查内容与压缩方式；真实 Taildrop 收发仍需在已登录的设备上验证。

| 范围 | 命令 |
| --- | --- |
| Android JVM 测试（仅需 JDK） | `sh tests/android.sh` |
| 模块发布校验 | `sh tests/module.sh` |
| Go 桥接（主机可运行部分，工具链版本见 [go.mod](../tools/android/core/go.mod)） | `go -C tools/android/core test -race ./bridge` |
| 原生监督进程，Linux 普通用户，需支持 C++20 的 g++ | `python3 tests/guard.py` |
| 绕行内核验证 | 在独立 Android 网络命名空间中运行 ARM64 Linux 测试程序，指定 `TN_NETNS=1` 和私有 `TN_TEST_DIR`。测试会校验与 PID 1 的网络命名空间不同 |
| 全新安装模拟 | 在仓库根目录执行 `bash tests/install.sh dist/TailNova-1.0.0-full.zip`。使用隔离目录模拟 Android 命令，仅用于本地可信构建。 |
| 打包目标与架构 | `python tests/package-cli.py`（临时产物验证两端的目标选择及双架构清单，无需交叉工具链） |
| 成品检查 | `python tests/check_package.py dist/TailNova-1.0.0.zip dist/TailNova-1.0.0-full.zip`，按实际版本替换文件名 |
| Windows 原生与 Go 互操作 | `.\tests\windows-native\test.ps1`（需 Go 在 PATH 中，或设置 `GO` 指向 go 可执行文件） |
| Android 对端选择（需要 Android 34 的 `android.jar`） | `.\tests\clipboard\test.ps1` |
| Linux 原生单元、协议与 GTK 剪贴板 | `bash tests/linux-native/test.sh` |

发布前需覆盖设备重启、切换账号、隧道重建、锁屏与解锁、端口被阻止，以及大文本和文件同时传输。核对收到的实际文本和发件端结果。
