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

Linux 桌面打包仅去除包内 GUI 和核心切换助手副本的调试段，保留本地调试构建。各平台和聚合校验清单在成功出包后同步更新。`python tools/clean_build_cache.py` 预览过期的桌面核心、更新器缓存；确认没有其他构建正在运行后可添加 `--apply` 清理，保留当前和每目标上一版本以及不完整缓存，不触及 `dist` 或 `_history`。

Linux 桌面打包会检查归档本身：安装树中的公共目录须为 root 所有、权限为 0755，保证普通用户能访问程序、图标及应用入口。请在干净系统或快照、普通桌面用户身份下验证安装包；不要递归修改系统目录权限。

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

Windows 托盘进程、Linux 客户端与 Android Root 服务在各自 Tailscale IPv4 地址上监听 TCP 43821。Android 套接字绑定 `tailscale0`，Windows 使用 `TailNova` 网卡的接口索引，Linux 绑定 `tailnova0` 的 IPv4 地址并监听 netlink 地址事件。未登录、接口不可用、Windows 桌面会话断开或 Android 主用户首次解锁前均无法正常接收文本。桌面锁屏期间保留接收监听，暂存最新一条；解锁后确认仍为同一节点身份及内核，再写入剪贴板。Android 订阅网络核心的接口变更事件，在接口地址或索引变化时重启监听。Windows 通过系统地址变更通知重新绑定，Linux 在 `tailnova0` 地址或索引变化时重绑监听。

Android 每次发送选择一个在线目标；Windows 和 Linux 通过主页的「每次选择」「按勾选」切换发送方式，设备开关持久保存多个接收目标，一次剪贴板快照按目标分别投递。离线展示不改变实际连接的在线授权条件。收件端根据真实连接源地址和本机 Tailscale 状态核对账号、节点、平台、在线状态及地址，写入前再次确认。Windows 通过受保护命名管道查询 LocalAPI，读取失败时终止本次操作；Linux 通过自带内核的 Unix LocalAPI 套接字查询；Android 在核心内读取 LocalBackend 状态。三个平台都接受同账号、无标签的在线 Windows、Linux 和 Android 节点，排除本机。桌面自带核心冲突守卫及私有 DNS、防火墙规则由 tests/desktop/core-bypass/check.py 的锁定模块临时副本验证，生产构建与测试使用同一套 exact overlay 和源码注入清单，测试只运行指定 TailNova fixture，不控制实际服务。Linux 的真实事件订阅 fixture 默认跳过；使用独立 dbus-run-session，并在其子进程中将 DBUS_SYSTEM_BUS_ADDRESS 设置为该 session 地址、TAILNOVA_TEST_PRIVATE_DBUS=1 后运行，即可验证模拟 systemd 的两种启动顺序及单位创建事件。已勾选的发送目标不限制接收来源。

**信任范围**　文本依赖 Tailscale 隧道保护，没有独立应用层加密或配对。能访问端口的同账号对端上的程序可以发起写入。请用 Tailscale 访问策略和防火墙限制双方设备与端口，避免将端口转发到其他网络。文件、文件夹和图片仍通过 Taildrop 发送。

[Android 核心](../tools/android/core/bridge/clipboard_android.go)、[Windows 和 Linux 共享的传输层](../desktop/common/protocol.cpp) 使用一次连接一次 HTTP PUT，路径为 `/clipboard/<目标UserID>:<目标NodeID>`。仅接受固定请求头、明确长度和 1–262144 字节的 UTF-8 纯文本，拒绝 NUL。发送端收到 `100 Continue` 才发送正文。Windows/Linux 设置桌面剪贴板成功后返回 `204 No Content`，锁屏期间暂存最新文本后返回 `202 Accepted`；Android 完成系统写入调用后返回 `202 Accepted`，无法确认每个输入法已经读取。三端发送器均识别两种回执，分别显示接收与写入状态。超时或断开后不自动重发。Android 入队回执或完成回执丢失时，仅查询原任务 ID；明确拒绝或队列满时不查询也不重发。

桌面端最多保留一条待写文本，仅在当前用户会话内存中保存；退出接收器或节点身份失效时不能继续写入。Windows 利用既有接收线程和 WTS 会话通知，Linux 利用既有后台状态查询和锁屏通知，不增加常驻进程。

Android 锁屏写入后，[解锁刷新](../android/app/src/module/java/com/aisyle/tailnova/ClipRefresh.java)最多保留最新一条 120 秒。复核网络权限和原剪贴板标记后最多重写一次。系统检查与写入并非原子操作，可能覆盖并发复制的内容。

## 运行测试

详细目录、统一入口、依赖和安全验收方式见 [测试指南](../tests/README.md)。在仓库根目录运行 `python tests/run.py --list` 查看所有测试组，`python tests/run.py quick` 执行无需桌面编译的便捷测试，`python tests/run.py all` 执行当前平台完整的安全源码回归。已有原生测试二进制可使用 `desktop --no-build`。

两端原生测试共享 [desktop-transfer](../tests/desktop/common/desktop-transfer.cpp)、LocalAPI 夹具及确定性数据，验证 256 KiB UTF-8 正文、桌面写入回执、流式收发、取消、身份校验和 ZIP 精确内容。GTK 测试使用私有 Xvfb/D-Bus 会话，Windows 使用独立注册表、文件、服务与 Shell 夹具。真实 Taildrop 仍需在已登录测试设备上验证。Android 的 JVM / SDK 测试集中于 `tests/android/`，Go 测试保留于对应 Go 包。

| 范围 | 命令 |
| --- | --- |
| 快速测试 | `python tests/run.py quick` |
| Android Java（仅 JDK/需 SDK34） | `python tests/android/test.py jvm` / `python tests/android/test.py sdk` |
| Android 主机端桥接与运行时 | `python tests/run.py android`；Linux 无 JDK 环境可运行 `python3 tests/run.py android-runtime` |
| Windows/Linux 原生、协议和 UI | `python tests/run.py desktop` |
| Python 离线打包/缓存测试 | `python tests/run.py packaging` |
| 当前版本成品校验 | `python tests/run.py artifacts`（先准备全部七件安装包） |
| Linux 完整模块模拟安装 | `bash tests/android/install.sh dist/TailNova-1.0.0-full.zip` |

发布前需覆盖设备重启、切换账号、隧道重建、锁屏与解锁、端口被阻止，以及大文本和文件同时传输。真实安装、专用网络命名空间等验收详细见测试指南；不纳入默认开发机安全测试。核对收到的实际文本和发件端结果。
