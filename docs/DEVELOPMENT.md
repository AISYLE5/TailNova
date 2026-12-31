# 开发指南

[使用说明](../README.md) · [架构](ARCHITECTURE.md) · [核心更新与发布](CORE-UPDATES.md) · [本地打包工具](../tools/README.md) · [测试指南](../tests/README.md)

本文供开发、构建、排查和验收使用；不重复描述传输协议和公开发布机制。

## 版本与接口

- 应用与 Android 模块共用 [module.prop](../android/module/module.prop) 的 version 和 Android versionCode。版本为规范稳定 x.y.z、每段不超过 65535；versionCode 为正十进制整数且不超过 2100000000。Python 打包时注入 APK 版本；桌面 CMake 同步生成 GUI 与 Windows PE 版本，Debian 包内部版本为 `<应用版本>+ts<核心版本>`。
- Android 包名为 `com.aisyle.tailnova`，Root 模块 ID 为 `tailnova`；minSdk 26、targetSdk 34、Java 源级别 11。TN1、`TailNova-ABI-1` 和桌面私有协议 1 是当前一致的协议标识，不是应用版本或打包修订。修改跨组件接口时同步构建并验证配套 APK、模块及核心。
- 三端默认核心版本和 Windows 的 Wintun 版本见 [core-lock.json](../desktop/core-lock.json)。Android 可通过构建标签指定其他上游版本。公开清单和打包修订见[版本和更新通道](CORE-UPDATES.md#版本和更新通道)。

## 构建

### 脚本权限

Windows 上从文件重新建立 Git 索引时，首次暂存后核对下列脚本的模式。已有提交的正常检出保留仓库记录的权限。

~~~powershell
git update-index --chmod=+x -- desktop/linux/build.sh desktop/linux/package-prepare desktop/linux/package.sh desktop/linux/postinst desktop/linux/postrm desktop/linux/tailnova tools/android/core/build-binaries.sh tools/android/core/port-android.sh
git ls-files -s | Select-String '^100755'
~~~

### 环境与输入

| 目标 | 必需环境 |
| --- | --- |
| 通用 | Python 3.9+、Git；Windows 还需 Git for Windows 的 sh |
| Android APK | JDK 17+、Android SDK Platform 34、Build Tools 34.0.0（AAPT2、D8/R8、zipalign、apksigner） |
| Android 完整/精简模块 | APK 工具、Android NDK r27d（Windows/Linux x86-64 宿主）、已验证 ARM64 Android 核心种子 |
| Android Go 核心 | Linux 或 WSL、Git、Python 3、目标上游标签所需的 Go 工具链及常用 Linux 构建工具 |
| Windows 桌面 | PowerShell 7、Go（符合锁定上游版本要求）、CMake 3.25+、Ninja、NSIS、适配 amd64 的 MinGW-w64 和适配 ARM64 的 LLVM-MinGW |
| Linux 桌面 | Go（同上）、CMake 3.20+、Ninja、pkg-config、GTK4 4.10+、libadwaita 1.4+、GLib/GIO、zlib 开发包、dpkg-dev（含 dpkg-shlibdeps）；双架构打包需要另一架构的交叉工具链与开发包 |

SDK 可用 `ANDROID_SDK_ROOT` 或 `ANDROID_HOME` 指定，也支持仓库本地的 `build/android-14/` 工具和 `build/android-34/android.jar`；NDK 使用 `ANDROID_NDK_HOME` 或 `build/android-ndk-r27d`。Go 主机测试分别遵循 [bridge go.mod](../tools/android/core/go.mod) 和 [updater go.mod](../desktop/updater/go.mod)；构建核心还需满足目标上游 go.mod。环境变量、缓存位置及种子用法见[本地打包工具](../tools/README.md)。

### 安装包

在仓库根目录运行（Linux 可用 python3）：

| 命令 | 产物 |
| --- | --- |
| `python tools/package.py all` | APK、完整与精简 Android 模块，以及本机桌面端的 amd64/arm64 安装包 |
| `python tools/package.py android` | APK、完整与精简 Android 模块 |
| `python tools/package.py apk` | APK |
| `python tools/package.py windows` | 两种架构 Windows EXE（仅 Windows） |
| `python tools/package.py linux` | 两种架构 Linux DEB（仅 Linux） |

[package.py](../tools/package.py) 从统一应用版本派生文件名，各目标成功构建后写入 `dist/`，核对并更新当前版本的各平台与聚合 SHA-256 清单；同名且内容变化的旧产物备份至 `dist/_history/`。每次构建在 `build/work/packages/` 下独立暂存，成功后清理，失败保留打印出的构建目录。工具不安装产物、提交、推送或发布 GitHub Release。

- [Android 构建器](../tools/android/package.py)：先检查种子，AAPT2 处理资源，javac 分别编译 src/main/java（APK）与 src/module/java（模块 bridge.dex），并共用 src/shared/java。APK 默认 R8（`TAILNOVA_R8=0` 改用 D8），模块桥使用 D8；APK 对齐、签名及校验。NDK 编译 ARM64/API 26 的 tn-guard，再按 [module-files.txt](../tools/android/module-files.txt) 打包。**Android 模块打包不会重编译 Go 核心。** 修改 bridge 或更新协议后，先重建 ARM64 核心再生成完整模块。精简模块依赖线上发布的核心，联调未发布协议时使用完整模块。

- Windows [打包器](../desktop/windows/build.ps1)：CMake/Ninja 编译 GUI、验证 PE 架构；准备锁定核心及独立更新器，NSIS [安装脚本](../desktop/windows/package.nsi) 生成 EXE，包含 Wintun 和许可文件。
- Linux [构建脚本](../desktop/linux/build.sh) 和 [DEB 脚本](../desktop/linux/package.sh)：CMake/Ninja 编译 GUI、准备核心与更新器，组装 CLI、服务单元、桌面入口及安装脚本，利用 dpkg-shlibdeps 生成运行库依赖。只去除包内 GUI 和更新器的调试段，保留本地调试构建；校验包内 ELF 架构、root 所有权及公共目录权限。不要为了测试递归修改系统目录权限。

仅开发本机 GUI 可以运行对应平台原生构建入口：

```powershell
pwsh -NoProfile -File desktop/windows/build.ps1 -Arch amd64
```

```sh
bash desktop/linux/build.sh --arch amd64
```

按实际主机架构替换 amd64 为 arm64；完整桌面打包仍需两种架构。发布 CMake 构建目录和独立测试目录见 [tools/README.md](../tools/README.md#本地构建目录)。

### 核心种子

**Android**：在 Linux/WSL 中构建指定上游稳定标签，例如：

```sh
bash tools/android/core/build-binaries.sh v1.106.7 2
```

版本与修订仅作调用示例。未指定版本时读取构建锁；省略修订时读取[各平台修订](../tools/core-revisions.json)。脚本通过校验后刷新 `build/seed-bin/tailscaled-arm64`。也可用 `TS_ANDROID_CORE` 指定已核验的 ARM64 `tailscaled`，需保留同名的 `.json` 与 `.LICENSE` 附件。打包前检查源码输入摘要、核心内容摘要、ELF、ABI、更新通道及必需核心能力，静态检查不能替代实机验收。修改 Go 桥接或移植后应重编译核心并使用完整模块进行验证。

**桌面**：[core.py](../tools/desktop/core.py) 根据 core-lock、目标平台和架构、源码注入和精确 overlay 输入生成缓存键，在 `build/seed-bin/desktop/` 下验证或构建种子；缓存未命中会编译私有 Go 核心。构建校验上游 Go 模块 sum 和 Windows Wintun 固定归档 SHA-256，文件及架构检查通过后写出种子元数据。生产构建与私有核心测试使用同一源码注入及覆盖逻辑。 [updater.py](../tools/desktop/updater.py) 单独维护更新器缓存。

升级本地桌面构建锁时（示例版本需按实际目标替换）：

```sh
python tools/desktop/update_core.py 1.106.7
# 核对候选锁后写入：
python tools/desktop/update_core.py 1.106.7 --write
```

检查升级后的 [公共 CLI 覆盖](../desktop/common/core-cli-overlay.json)、[绕行覆盖](../desktop/common/core-bypass-overlay.json) 及平台专属 overlay 是否仍精确匹配，构建并测试 Windows/Linux 目标，按需生成独立核心候选；锁变更不会自行推进公开清单。

### 签名与缓存

开发 APK 默认使用 `android/app/keystore/tailnova.jks`（不存在时生成），可通过 `TAILNOVA_KEYSTORE` 指定已有密钥、通过 `TAILNOVA_KS_PASS` 提供密码。发布构建设置 `TAILNOVA_RELEASE_BUILD=1`，必须显式指定已有 keystore、密码和 `TAILNOVA_APK_CERT_SHA256` 固定证书 SHA-256，禁止自动生成发布密钥。应用升级须沿用签名；密钥、SDK、缓存、本地工具和生成制品不提交。正式公钥及核心/安装包签名见[签名密钥与发布门禁](CORE-UPDATES.md#签名密钥与发布门禁)。

缓存清理见[桌面核心与离线种子](../tools/README.md#桌面核心与离线种子)。

## 运行检查

### Android（Root 终端）

以下命令查询本机状态，不启停服务或替换核心：

```sh
cd /data/adb/tailscale || exit 1
bin/tn-guard ping && echo "guard OK"
bin/tailscaled --tailnova-info
bin/tn-guard api status
bin/tn-guard api bypass
```

| 结果 | 排查方向 |
| --- | --- |
| `guard OK` | 监督进程可达；失败时检查模块启用状态、Root 权限和安装版本 |
| `TailNova-ABI-1 <版本> <修订>` | 本地核心文件版本/ABI；不代表进程正在运行 |
| `backend=Running`、本机 `online=true` | 核心报告在线，不能据此判断所有目标设备可达 |
| `NoState`、`NeedsLogin` 或 `online=false` | 检查核心启动状态、账号、网络、DNS 及控制服务器连接 |
| 绕行 `active` 小于 `total` | 检查逐条禁用、核心/出口节点状态、受保护路由、接口及本机网络条件 |

KernelSU 可能将模块暂存在 modules_update；安装后若服务已启动，重启后仍应复核新开机脚本与挂载。监督日志与核心日志位于 `/data/adb/tailscale/run/`，可用 `tailscaled.service status` 和 `tailscaled.service log service` 辅助诊断。节点状态、备份、原始日志可能包含密钥和设备信息，不应公开上传。

### Windows / Linux

```powershell
# Windows PowerShell
Get-Service TailNovaCore
tailnova status
tailnova ip -4
tailnova version --daemon
```

```sh
# Linux
systemctl status tailnova-core.service
tailnova status
tailnova ip -4
tailnova version --daemon
```

区分自带系统服务状态、核心登录/IPN 状态、运行 daemon 版本、桌面接收器与发送目标状态。不要用官方客户端的状态作为 TailNova 的状态依据。若服务冲突，按[桌面端说明](../desktop/README.md)处理；独立更新或安装事务中断见[核心更新及恢复](CORE-UPDATES.md#核心更新及恢复)。

## 模块配置

Android Root 配置目录为 `/data/adb/tailscale/`，优先使用界面或控制入口修改。

| 文件 | 格式与用途 |
| --- | --- |
| `udp.port` | 十进制 0–65535，默认请求 41641，0 为自动分配；守护进程重启后生效 |
| `runtime.conf` | UTF-8 文本，每行 `键=值`、无空格与引号；监督进程启动时读取，建议权限 0600 |
| `bypass-<sha256(profileID)>.json` | 当前档案的 UTF-8 JSON 规则数组；逐条启停 |
| `bypass-profile` | 上次明确确认的档案 ID；停机时仅供只读展示，必须启动并取得当前会话才能提交修改 |
| `taildrop.dir` | 规范的 `/storage/` 下绝对路径，默认 `/storage/emulated/0/Download/TailNova`；保留路径中的空格 |

| runtime.conf 变量 | 默认 | 有效值 |
| --- | --- | --- |
| `TS_UPDATE_AUTO` | true | true / false |
| `TS_UPDATE_INTERVAL_HOURS` | 24 | 1–168 小时 |

绕行规则使用统一 JSON 模型（Android 当前 profile 对应的 `bypass-<sha256(profileID)>.json`，桌面端当前 profile 的 `TailNovaBypassRules`）：

```json
[
  {"name":"校园网","enabled":true,"destination":"100.100.100.100/32","interface":"wlan0","localNetwork":"10.252.0.0/15","protocol":"tcp","ports":"80,443,8000-8100","when":"core"},
  {"name":"IPv6 局域网","enabled":false,"destination":"fd00:1234::/64","interface":"system","localNetwork":"","protocol":"all","ports":"*","when":"exit"}
]
```

`interface` 写实际接口名或显式 `system`（当前系统实际默认出口，不确定时等待）；`localNetwork` 留空或指定所选出口的本机网络条件；`when` 为 `core` 或 `exit`。协议为 `all`、`tcp`、`udp`、`both` 或 `icmp`（根据目的地址族选择 ICMP/ICMPv6），全部端口为 `*`，TCP/UDP 支持逗号和起止端口。Windows 只接受 `all`。最多 32 条规则、64 个匹配选择器、7800 UTF-8 字节；目的默认路由和保留地址不可用于普通绕行。Android/Linux 的窄 CGNAT 例外要求具体接口、明确本机网络和有限 TCP/UDP 端口，MagicDNS 53 始终保留。超过限制、无效 CIDR 或同优先级交叠会返回具体规则错误。核心正在使用的策略、接口或网络条件变化时重新协调；缺少可用接口、网络或本机路由的规则单独等待，不影响其他已满足条件的规则。

Linux 使用有所有权标记的策略路由及目的限定专属表，Android 使用 netd 的接口路由表；Windows 使用隧道路由排除、IP Helper 指定接口及 WFP 确认。测试不登录 Tailnet。真实网络换网、休眠恢复、接口消失、各类内核及 WFP 应用/撤销必须在隔离设备或虚拟机验收。Android UI 提交 `config`、预期旧配置、`scope` 和 session；桌面 UI 使用 `{"expectedAccount":"owner:node","expectedSession":"32hex","expected":[...],"rules":[...]}`，拒绝过期档案的修改。不兼容旧配置格式。

## 运行测试

统一入口 [tests/run.py](../tests/run.py) 在仓库根运行，详细依赖、隔离环境和专项夹具见[测试指南](../tests/README.md)。

| 测试组 | 命令 | 覆盖及依赖 |
| --- | --- | --- |
| 查看分组 | `python tests/run.py --list` | 列出入口和要求 |
| 快速 | `python tests/run.py quick` | Python 离线夹具、JVM、Go 主机 bridge/updater；不需要 SDK 或桌面编译 |
| Android | `python tests/run.py android` | JVM、SDK34、Go bridge；Linux 额外运行模块及 Guard 夹具 |
| Android 运行时 | `python tests/run.py android-runtime` | 仅 Linux 的模块脚本、C++20 Guard；不需 JDK/SDK |
| 桌面 | `python tests/run.py desktop` | 本机原生 C++、传输、UI、隔离安装/服务夹具、Go updater、私有核心测试 |
| 私有桌面核心 | `python tests/run.py desktop-core` | 锁定上游源码精确 overlay、绕行、会话授权及冲突保护、CLI 编译 |
| 打包 | `python tests/run.py packaging` | Python 离线打包/缓存/布局/归档/策略夹具 |
| 成品 | `python tests/run.py artifacts` | 当前版本七个安装包与 SHA-256 清单；只读，存在核心候选时一并校验 |
| 已签名发布候选 | `python tests/run.py release` | 离线复验七件安装包、四份候选清单及五个核心包 |
| 完整源码回归 | `python tests/run.py all` | 当前宿主安全源码回归，不含真实安装及成品验收 |

原生测试已有二进制时可用 `desktop --no-build`、`all --no-build`。Windows 原生测试目录为 `build/windows-tests-<arch>`，Linux 为 `build/linux-tests`，不覆盖发布构建。Go 测试与生产包同目录，其余测试集中在 tests/；Windows 额外运行 Go bridge 与 C++ 原生协议互操作测试。

常用单项入口：

```sh
python tests/android/test.py jvm
python tests/android/test.py sdk
go -C tools/android/core test -mod=readonly -count=1 ./bridge
go -C desktop/updater test -mod=readonly -count=1 ./...
```

Linux GTK 与 Windows 安装/Shell 测试均使用隔离夹具；平台依赖和单项入口见[测试指南](../tests/README.md)。[desktop-transfer](../tests/desktop/common/desktop-transfer.cpp) 使用生产协议及确定性文件数据，验证流式收发、取消、身份及 ZIP 内容。

### 发布前验收

默认测试不会安装应用、更改真实服务、登录 Tailnet 或操作真实共享目录。真实设备/VM 验收、真实候选核心切换、专用网络命名空间及服务状态事件测试各有显式入口，不能把源码测试通过等同于实机验证通过。

- 完整 Android 包模拟安装（Linux）：`bash tests/android/install.sh dist/TailNova-1.0.0-full.zip`（按实际应用版本替换文件名）。Android 核心、Windows 安装包架构、Linux DEB 静态校验及真实 daemon 夹具见[制品与真机验收](../tests/README.md#制品与真机验收非默认)。
- 使用专用设备验证重启、Root/桌面授权、账号切换、地址变化与隧道重建、核心更新/恢复、锁屏/解锁、多个发送目标、文本与文件并发、取消、端口被阻止、同名收件、绕行与 Taildrive 读写权限。涉及真实系统服务、官方核心冲突或安装器的测试应在快照/测试机运行。
- 协议及安全边界见[剪贴板直传](ARCHITECTURE.md#剪贴板直传)。核对实际接收内容与发送结果；网络可达性、真实传输速度及资源消耗需通过目标环境实测，不由源码回归推断。

### Android 收件核对

收件事务按本机档案及稳定 item ID 保存。已确认持久化的本地目标仅重试 ACK；如果此前发布结果确实未知，保留源项并提示先核对。本机收件诊断命令使用当前账号、会话和 item ID（不用文件名）。将三个变量设置为相应实际值后，在 Root 终端运行：

```sh
/data/adb/tailscale/bin/tn-guard api receive-retry "$ITEM_ID" "$ACCOUNT" "$SESSION"
```

此命令重新验证、恢复同一事务，仅在相同账号和当前会话下运行，不会清空旧事务以盲目发送。准备结果失效时保留源、按同一 ID 重新复制到当前经授权目录；发布结果仍未知时继续保留源。
