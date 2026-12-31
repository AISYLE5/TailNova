# TailNova 架构

[使用说明](../README.md) · [开发指南](DEVELOPMENT.md) · [核心更新与发布](CORE-UPDATES.md)

本文说明源码组织、进程边界与数据流。面向用户的桌面操作见[桌面客户端](../desktop/README.md)，构建、测试和发布见上方文档。

## 源码目录

| 目录 | 职责 |
| --- | --- |
| `android/app/src/` | APK、模块剪贴板桥及两者共享的 Java 代码 |
| `android/guard/`、`android/module/` | Root 监督程序、安装和开机脚本 |
| `desktop/common/` | Windows/Linux 共享的 C++ 客户端逻辑及 Go 核心注入代码 |
| `desktop/windows/`、`desktop/linux/` | 原生界面、系统集成、核心平台适配和安装包 |
| `desktop/updater/` | 独立 Go 更新器 |
| `tools/common/core/`、`tools/android/core/` | 共享核心协议及 Android 移植、桥接和路由 |
| `tools/`、`feeds/`、`.github/workflows/` | 本地构建工具、公开更新清单和 CI/发布工作流 |
| `tests/` | 隔离回归及制品验收；Go 单元测试随源码包保存 |

## 组件与进程

| 平台 | 组件 | 职责 |
| --- | --- | --- |
| Android | Java 11 APK（Views/XML） | 发送、网络、设置、系统四页及发送前台服务 |
| Android | C++20 / Bionic `tn-guard` | 核心监督、Root 控制入口、自动更新调度 |
| Android | Go `tailscaled` 与按需 `bridge.dex`（`app_process` / Binder） | Tailscale 网络、Taildrop、文本传输、绕行和系统剪贴板调用 |
| Windows | C++20 / Win32 / Direct2D / DirectWrite / COM/OLE | 每桌面会话后台接收器、托盘、快捷键、按需界面和文件服务 |
| Linux | C++20 / GTK 4 / libadwaita / GLib/GIO | 用户级单实例客户端、托盘、快捷键、后台接收及按需界面 |
| Windows / Linux | 私有 Go `tailscale`、`tailscaled`（Windows 含 Wintun） | 各自系统服务、独立节点身份、隧道、LocalAPI、Taildrop、Taildrive 与绕行 |
| Windows / Linux | [独立更新器](../desktop/updater/) | 应用版本检查、核心更新及恢复；Windows 兼任网络 CLI 入口，不常驻 |

```mermaid
flowchart TB
    subgraph A["Android"]
        APK["APK / SendService"] -->|"su + TN1 控制"| G["tn-guard"]
        G -->|"监督 / 转发"| AC["tailscaled"]
        AC -->|"按需系统调用"| CB["bridge.dex"]
    end
    subgraph W["Windows"]
        WC["桌面客户端"] <-->|"LocalAPI"| WS["TailNovaCore"]
        WC --> WD["普通用户 Taildrive 文件服务"]
        WD <-->|"注册 / 共享事件"| WS
    end
    subgraph L["Linux"]
        LC["桌面客户端"] <-->|"LocalAPI"| LS["tailnova-core.service"]
    end
    AC <-->|"Taildrop"| WS
    AC <-->|"Taildrop"| LS
    WS <-->|"Taildrop"| LS
    AC <-->|"文本"| WC
    AC <-->|"文本"| LC
    WC <-->|"文本"| LC
```

各端复用 Tailscale 控制面、隧道和文件传输机制。普通网络流量不经过 GUI 或额外转发代理。

## 共享核心私有协议 v1

[tools/common/core](../tools/common/core/) 向三端注入统一的状态、能力、会话、配置事务及收件协议。

- 私有协议版本为 1，文本能力通过上游 Hostinfo 的 `tailnova-v1` 应用标记精确识别；普通文件能力仍由 Taildrop 授权决定，不要求文本协议兼容。
- 设备按账号和稳定节点 ID 标识；本机账号键在同档案重启后稳定。32 字符十六进制会话代次在档案、节点身份或核心状态变更时轮换，并撤销旧会话请求。
- 核心在同一状态锁中生成紧凑的设备、配置和会话快照；单目标操作使用节点索引而非枚举全网。状态及会话失效独立通知，不因任意传输进度重载全量状态。
- 修改配置时携带当前账号、会话及预期旧值；不同平台保留必要的原生交互与系统适配，不兼容旧私有协议。

## Android

### 生命周期与控制

- [service.sh](../android/module/service.sh) 在开机时启动 [tn-guard](../android/guard/guard.cpp)。监督进程等待 Android 启动完成，使用单线程事件循环（epoll、signalfd、inotify、timerfd）处理核心退出、控制请求、文件变化与维护定时器。根据模块启用状态及用户期望状态管理核心；异常退出后退避恢复，手动停机不触发恢复。
- Root 数据目录为 `/data/adb/tailscale/`，监督套接字为 `run/guard.sock`，核心控制套接字为 `run/core.sock`，另有上游 LocalAPI 套接字 `tailscaled.sock`。核心控制使用 TN1，检查 Unix 对端 UID 为 0，控制套接字权限为 0600。
- [Root.java](../android/app/src/main/java/com/aisyle/tailnova/Root.java) 与 [Api.java](../android/app/src/main/java/com/aisyle/tailnova/Api.java) 通过 su 授权及原生会话传递参数和结果。服务运行时请求由核心处理，停机时可按需执行相应本地管理命令。
- [port-android.sh](../tools/android/core/port-android.sh) 应用 [Android 平台补丁](../tools/android/core/patches/android-core.patch)，[embed.py](../tools/android/core/embed.py) 将 [Go 桥接](../tools/android/core/bridge/) 编入上游源码。桥接复用 LocalBackend、LocalAPI 和网络事件；核心 ABI 标识为 `TailNova-ABI-1`。

### 界面和状态

[MainActivity](../android/app/src/main/java/com/aisyle/tailnova/MainActivity.java) 负责四页导航、状态分发和发送页；NetworkPage、SettingsPage、SystemPage 分别负责其余页面，CoreUpdate 管理手动更新确认。

- [StatusMonitor](../android/app/src/main/java/com/aisyle/tailnova/StatusMonitor.java) 前台维持一条状态订阅；[核心控制实现](../tools/android/core/bridge/control_android.go) 按 300 毫秒窗口合并状态、健康和会话事件，发送去重的紧凑 JSON，不采集 WireGuard 连接统计。APK 合并原始帧后仅解析最新快照，按变化区块更新；断开后以 2–60 秒退避重连，退出前台、拒绝 Root 或明确停机时停止相应重连。
- [PageAvailability](../android/app/src/main/java/com/aisyle/tailnova/PageAvailability.java) 按模块状态控制页面开放。已确认模块后的单纯超时仍允许使用独立绕行入口；[ControlMutation](../android/app/src/main/java/com/aisyle/tailnova/ControlMutation.java) 保留待确认修改，失败恢复确认值。登录由 LocalAPI 授权事件驱动，不额外探测网络健康。

### 发送与接收

- [SendService](../android/app/src/main/java/com/aisyle/tailnova/SendService.java) 与 [SendQueue](../android/app/src/main/java/com/aisyle/tailnova/SendQueue.java) 按文件/文本分为独立 FIFO 通道，共用 32 个接收目标及 128 MiB 队列预算；每任务最多 2048 个 URI、512 KiB Binder 授权元数据。发送前按内容类型验证接收能力，目标按稳定本机账号记忆（包括离线设备）。任务绑定账号、会话和目标。前台服务按任务提供进度与取消通知，按需持有可续期唤醒锁，完成后停止；退出 Activity 不打断任务。
- [Stage](../android/app/src/main/java/com/aisyle/tailnova/Stage.java) 复用已验证不可变的密封文件；单目标、已知长度的非普通文件流可直接发送，其余普通可变文件或未知长度来源先暂存一次。提供器由有界工作线程读取，暂存受磁盘空间约束，图片及准备资源计入队列预算。剪贴板图片转为 PNG。核心[文件入口](../tools/android/core/bridge/file_android.go) 校验目标及 Taildrop 权限，按 LocalAPI 结果确认。
- [ClipSubmit](../android/app/src/main/java/com/aisyle/tailnova/ClipSubmit.java) 与 [ClipBatch](../android/app/src/main/java/com/aisyle/tailnova/ClipBatch.java) 提交独立文本任务 ID；回执丢失时查询原 ID，不重复提交正文。核心保存有界的近期结果与取消记录。文件和文本均通过独立 TN1 请求取消，不撤回已确认送达的内容。
- [收件实现](../tools/android/core/bridge/delivery_android.go) 通过共享私有 inbox 收件，新文件、核心就绪、账号事件触发导出，失败才有界重试。收件目录以核心配置为准；APK 持久记录 SAF 读写授权及恢复事务（默认 Downloads 子目录例外），Root 侧限制为所有者公共存储和合法可移动存储，不进入其他用户或受保护目录。三端收件事务见下节。

### 设备配置

Android 网络页管理出口节点、子网路由、DNS、入站限制和 Web 客户端；SSH 及无线 ADB 位于设置页的服务分组，按核心能力和运行状态提供。绕行采用[共享规则模型](../tools/android/core/bridge/config.go)，按稳定 profile ID 保存，支持双栈目的地址、协议/端口、出口接口、本机网段及生效条件。配置与网络事件触发 [策略协调](../tools/android/core/bridge/policy_linux.go)，不因此重启核心。

基础转发与绕行复用 [netd 路由解析](../tools/android/core/route/)，按地址族和实际规则识别默认表及 metric。显式系统/VPN 安全规则优先；绕行使用 18100–18163，核心使用 18200–18204 策略槽，各自维护所有权及应用代次。配置格式和约束见[模块配置](DEVELOPMENT.md#模块配置)。

## 桌面端

### 共享层

[desktop/common/](../desktop/common/) 直接编入两端 CMake 工程；[desktop.cmake](../desktop/common/desktop.cmake) 统一同职责源文件及应用版本来源。平台文件名如 `app.cpp`、`core.cpp`、`localapi.cpp`、`receiver.cpp`、`queue.cpp` 分别对应命令分发、后台协调、核心接口、监听和发送队列。

| 公共模块 | 职责 |
| --- | --- |
| [status.cpp](../desktop/common/status.cpp)、[status-events.hpp](../desktop/common/status-events.hpp) | 状态与偏好 JSON、稳定设备身份、事件筛选；离线设备只用于界面展示，不进入在线传输授权表；出口节点列表独立筛选 |
| [protocol.cpp](../desktop/common/protocol.cpp)、[local_http.hpp](../desktop/common/local_http.hpp) | 文本协议、连接与身份复核；有界 LocalAPI HTTP 响应解析 |
| [jobs.hpp](../desktop/common/jobs.hpp)、[progress.cpp](../desktop/common/progress.cpp) | 一份负载对应多个接收者，文本与文件独立通道；共用 32 个接收目标及 128 MiB 负载预算（含执行中）；逐目标进度、取消和结果 |
| [files.cpp](../desktop/common/files.cpp)、[zip.cpp](../desktop/common/zip.cpp) | LocalAPI 文件流发送；普通文件已知长度，文件夹流式 ZIP，根据条目选择 STORE 或 DEFLATE；图片走 PNG；收件临时写入、同步、无覆盖发布，复核身份后删除核心副本 |
| [ui.hpp](../desktop/common/ui.hpp)、[workspace.hpp](../desktop/common/workspace.hpp)、[theme.hpp](../desktop/common/theme.hpp)、[clipboard.hpp](../desktop/common/clipboard.hpp) | 四页导航（主页、网络、共享、设置）、控件与交互定义、中英文案、语义色板、剪贴板读取及限制 |

私有 LocalAPI `/localapi/v0/tailnova-status` 由[共享核心状态模型](../tools/common/core/state.go)提供紧凑状态，支持仅身份及可选 Prefs 查询，分别暴露 Taildrop 文件、文本与出口节点能力；通过 `/localapi/v0/tailnova-peer?key=账号:节点ID` 或 `?ip=IPv4` 单节点索引查询复核发送目标和实际来源，使用同一紧凑 JSON 结构；不为单次传输枚举全网。状态/会话失效事件分别通知，后台不读每份 peer 增量。发送方式、目标勾选及界面行为见[桌面客户端发送与接收](../desktop/README.md#发送与接收)。Windows 文件管理器/CLI 请求进入统一后台队列，接收不受发送目标勾选限制。

后台接收器独立于 GUI 窗口：关闭设置窗口释放可见界面并停止全量状态刷新，后台保留轻量会话失效监听，不关闭托盘、快捷键、发送任务或接收；退出客户端才停止桌面收发，核心系统服务独立运行。自动收件使用 LocalAPI 长等待，不维持常驻收件 CLI；失败按 10、20、40、60 秒退避，成功或配置变更后重置。网络、服务及桌面会话事件驱动监听重绑。

### 三端收件事务

[共享 inbox](../tools/common/core/inbox.go) 以本机档案隔离私有收件目录，并用实际文件 generation 与档案派生跨核心重启稳定的 64 字符十六进制 item ID。同名新文件拥有不同 ID。列表按 ID 游标分页，单项异常不阻断其他项；读取与删除须通过当前账号和会话授权。核心在发布及 compare-delete 的共享锁内复验文件身份，读取接受会话撤销。

客户端先记录临时文件身份与目标路径，再独占、无覆盖地发布并同步目标目录；写入按 item ID 的 COMMITTED 事务后才确认源项，收到持久确认或已持久消失结果才退休事务。中断后只恢复同一 ID，结果不明时保留源并提示核对，不删除新同名源。桌面导出由普通用户进程执行。

桌面上传、ZIP 流及导出采用 5 分钟读写停滞限制；Android 上传按管道读取和对端进度续期。单次传输上限 24 小时，Java 看门狗另留 30 秒。桌面删除确认最多 5 秒，Android 最多 10 秒；独立的收件长等待不占用传输期限。

### 平台适配与核心隔离

| | Windows | Linux |
| --- | --- | --- |
| 自带服务 | `TailNovaCore`（SCM） | `tailnova-core.service`（systemd） |
| 官方服务（仅监测） | `Tailscale` | `tailscaled.service` |
| 隧道接口 | TailNova 网卡 | `tailnova0` |
| LocalAPI | TailNova 专用受保护命名管道 | `/run/tailnova-core/tailscaled.sock` |
| 客户端配置 | HKCU 下 TailNova 配置 | XDG 配置目录下 `tailnova/config.ini` |
| 事件与交互 | SCM、地址变更、WTS 会话通知；Win32 托盘与全局快捷键 | systemd D-Bus、netlink、会话通知；GDK4 剪贴板、XDG GlobalShortcuts、StatusNotifierItem/DBusMenu |

Windows [core.cpp](../desktop/windows/core.cpp) 与 Linux [core.cpp](../desktop/linux/core.cpp) 协调后台收发；对应平台的 [Windows LocalAPI](../desktop/windows/localapi.cpp) 和 [Linux LocalAPI](../desktop/linux/localapi.cpp) 仅访问自带核心。Windows 的常驻 IPN 会话还负责维持登录用户的连接；Linux 独立系统服务不依赖 GUI。Windows 使用 WTS 会话通知；Linux 通过 systemd-logind 校验同一用户的本地图形会话，依次尝试进程会话、XDG_SESSION_ID、唯一活动本地图形会话，并检查 Active 与 LockedHint。未知、歧义或非本地会话不视为解锁。发送绑定触发时的内容代次和可撤销会话。Windows 剪贴板读取由有界短寿命同用户 helper 隔离，不增加驻留进程。

[Windows 核心补丁](../desktop/windows/core-overlay.json) 和 [Linux 核心补丁](../desktop/linux/core-overlay.json) 隔离服务、节点状态、LocalAPI、网卡、DNS、路由及防火墙资源。自带核心在启动和运行过程中监测官方服务实际活动状态；官方服务仍活动或无法安全确定状态时采取保护性停机。不会主动操作官方服务，也不因官方服务停止而自动恢复自身。两服务启动及网络配置均为异步，不能将该保护解释为绝无瞬时竞争。

[桌面绕行实现](../desktop/common/core-bypass.go) 与 Android 共用结构化规则解析器，最多 32 条规则、64 个选择器。桌面规则保存在当前核心 profile Prefs，逐条启停；原子预期账号、会话及配置比较避免并发覆盖。两端保护受管理策略和受保护路由。Linux 支持双栈目的/协议/端口范围策略路由，使用专属所有权标记的路由和限定 CGNAT 返回流量防火墙例外；Windows 支持双栈地址排除及指定出口接口，保存专属路由恢复记录并等待 WFP 反馈。接口与目的路由变化事件按受影响的前缀触发增量配置，稳定选择器及专属表所有权保留；Windows 固定出口保护独立于出口节点 kill-switch，WFP 子进程使用唯一命令代次确认，退出立即使已应用状态失效，实际状态确认后才展示生效。不新增独立后台程序。

### Taildrive

桌面共享页展示本机 `drive:share`、远端 `drive:access` 权限及本机共享列表，未知权限不视为未开通。Windows [taildrive.cpp](../desktop/windows/taildrive.cpp)、Linux [drive-pane.inc](../desktop/linux/drive-pane.inc) 共用 [原生 C++ Taildrive 客户端](../desktop/common/drive.cpp)，通过私有 LocalAPI 读写共享，不再启动 Python 助手，使用系统目录选择器；新建、重命名及停止共享以账号/会话/本机文件所有者及完整旧共享作为原子条件，不能覆盖并发创建的同名共享。Linux 普通本机用户的共享路径和所有者在状态、偏好与通知序列化入口均按 owner 过滤。停止共享不删除本地文件。

Windows 由托盘按实际 IPN 共享事件启动 [core-drive.go](../desktop/windows/core-drive.go) 中的普通用户 WebDAV 文件服务；随机回环端口和密钥注册绑定当前用户、账号及 IPN 会话，使用 Job Object 回收子进程。退出托盘、有效桌面会话失效、账号切换或最后一项共享撤销时停止旧服务。Linux 使用核心的上游共享文件服务；共享页仅在需要读取或修改时派发有界的后台原生任务，关闭或隐藏后不维持额外进程或空闲线程。

三端远端访问入口提供上游 WebDAV 地址 `http://100.100.100.100:8080/`，由外部 WebDAV 客户端访问。实际读写权限由 Tailnet 策略决定；Android 不发布本地文件夹。

## 剪贴板直传

### 传输协议与授权

| 项目 | 约定 |
| --- | --- |
| 监听 | 尾网 IPv4 上的 TCP 43821。Android 绑定 `tailscale0`，Windows 使用 TailNova 网卡接口索引，Linux 绑定 `tailnova0` IPv4；地址或接口变化时重绑 |
| 请求 | 每连接一次 HTTP PUT，路径 `/clipboard/<目标UserID>:<目标NodeID>`；固定请求头、Content-Length、UTF-8 纯文本 1–262144 字节且不得含 NUL |
| 握手 | 对端通过首轮校验后返回 `100 Continue`，发送端才发送正文 |
| 完成 | `204 No Content` 表示桌面剪贴板写入成功；`202 Accepted` 表示桌面锁屏暂存或 Android 系统写入调用完成（不代表输入法已读取） |

由 [Android 协议](../tools/android/core/bridge/protocol.go) 和 [桌面协议](../desktop/common/protocol.cpp) 实现。发送端和接收端依据 Tailscale 状态检查真实连接地址、节点、账号与在线状态；文本限定同账号、无标签、非本机的 Windows、Linux、Android 对端，写入前再次校验。正文发送后超时或连接断开不会自动重发。文件、文件夹和图片另走 Taildrop。

**信任边界：** 文本依赖 Tailscale 隧道加密与访问策略，无独立应用层加密或配对。同账号且能访问端口的对端程序可以尝试写入；应使用 Tailnet 访问策略和防火墙限制端口，不转发至公网。

### 锁屏和会话

桌面锁屏期间在当前会话内存暂存最新一条文本；确认解锁后复核节点身份及核心再写入。接收器退出或身份失效即丢弃待写文本。Windows 非活动会话不能正常接收。

Android 由 [clipboard_android.go](../tools/android/core/bridge/clipboard_android.go) 按需调用 Java 剪贴板桥，在主用户可用时尝试系统写入。锁屏写入后，[ClipRefresh](../android/app/src/module/java/com/aisyle/tailnova/ClipRefresh.java) 最多保留最新一条 120 秒，优先监听解锁事件并作有界检查；确认网络权限和原剪贴板标记后至多补写一次。系统校验与写入不是原子操作，仍可能覆盖并发复制的内容。

单连接头部期限 2 秒、完整连接期限 12 秒，最多 4 个并发且单源最多 1 个。
