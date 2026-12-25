# TailNova 架构

[使用说明](../README.md) · [开发指南](DEVELOPMENT.md) · [核心更新与发布](CORE-UPDATES.md)

本文描述源码组织、进程边界、运行机制与安全约束。构建、测试及更新操作见对应文档。

## 组件与进程

| 组件 | 实现 | 职责 |
| --- | --- | --- |
| Android APK | Java 11、Android Views/XML | 四页界面（发送、网络、设置、系统）、账号与网络配置、发送任务、接收通知 |
| Android Root 模块 | NDK C++20 / Bionic，`tn-guard` | 核心启停、子进程监督、收件调度、更新交接、Root 控制入口 |
| Android 核心 | 适配 Android 的 Go `tailscaled` | Tailscale 网络、Taildrop、TN1 本地控制、文本传输和绕行 |
| Android 剪贴板桥 | Java DEX / `app_process` / Binder | 按需执行系统剪贴板写入、锁屏及用户状态校验 |
| Windows 客户端 | C++20 / Win32 / Direct2D / DirectWrite / COM/OLE | 每桌面会话的后台接收器、托盘、快捷键、按需 GUI 与发送窗口 |
| Linux 客户端 | C++20 / GTK4 / libadwaita / GLib/GIO | 单实例桌面应用、托盘、快捷键、后台接收与按需 GUI |
| 桌面核心 | 私有 Go `tailscale`、`tailscaled`，Windows 含 Wintun | 各自系统服务、独立节点身份、TUN、LocalAPI、Taildrop、Taildrive、绕行 |
| 桌面更新器 | [Go 程序](../desktop/updater/) | CLI 转发（Windows）、应用版本检查、核心更新与中断恢复（不常驻） |

```mermaid
flowchart TB
    subgraph A["Android"]
        APK["APK / SendService"] <-->|"su + tn-guard 控制"| G["tn-guard"]
        G <-->|"监督、TN1 请求"| AC["tailscaled"]
        AC <-->|"按需 Binder 调用"| CB["bridge.dex"]
    end
    subgraph W["Windows"]
        WC["桌面客户端"] <-->|"受保护的 LocalAPI 管道"| WS["TailNovaCore"]
        WC --> WD["按需 Taildrive 文件服务"]
        WD <-->|"注册 / 共享事件"| WS
    end
    subgraph L["Linux"]
        LC["桌面客户端"] <-->|"Unix LocalAPI 套接字"| LS["tailnova-core.service"]
    end
    AC <-->|"Taildrop"| WS
    AC <-->|"Taildrop"| LS
    WS <-->|"Taildrop"| LS
    AC <-->|"TCP 43821 文本"| WC
    AC <-->|"TCP 43821 文本"| LC
    WC <-->|"TCP 43821 文本"| LC
```

各端复用 Tailscale 的控制面、网络监控、隧道及文件传输机制。普通网络流量不经过 TailNova GUI 或独立转发代理。Android APK 与桌面 GUI 都不是网络服务本身。

## Android

### 生命周期与控制

- [service.sh](../android/module/service.sh) 在开机时启动 [tn-guard](../android/guard/guard.cpp)。监督进程等待 Android 启动完成，使用单线程事件循环（epoll、signalfd、inotify、timerfd）处理核心退出、控制请求、文件变化与维护定时器。根据模块启用状态及用户期望状态管理直接子进程；核心异常退出后退避恢复，手动停机不触发恢复。
- Root 数据目录为 `/data/adb/tailscale/`，监督套接字为 `run/guard.sock`，核心控制套接字为 `run/core.sock`，另有上游 LocalAPI 套接字 `tailscaled.sock`。核心控制使用 TN1，检查 Unix 对端 UID 为 0，控制套接字权限为 0600。
- [Root.java](../android/app/src/main/java/com/aisyle/tailnova/Root.java) 与 [Api.java](../android/app/src/main/java/com/aisyle/tailnova/Api.java) 通过 su 授权及原生会话传递参数和结果。服务运行时请求由核心处理，停机时可按需执行相应本地管理命令。
- [port-android.sh](../tools/android/core/port-android.sh) 应用 [Android 平台补丁](../tools/android/core/patches/android-core.patch)，[embed.py](../tools/android/core/embed.py) 将 [Go 桥接](../tools/android/core/bridge/) 编入上游源码。桥接复用 LocalBackend、LocalAPI 和网络事件；核心 ABI 标识为 `TailNova-ABI-1`。

### 界面和状态

[MainActivity](../android/app/src/main/java/com/aisyle/tailnova/MainActivity.java) 按需创建页面，复用设备列表行和已存在的控件。 [StatusMonitor](../android/app/src/main/java/com/aisyle/tailnova/StatusMonitor.java) 在前台维持一条状态订阅；[核心控制实现](../tools/android/core/bridge/control_android.go) 合并 300 毫秒窗口内的相关 IPN 事件并发送去重的完整 JSON 快照。断开时重新查询并按 2–60 秒退避；退出前台、Root 授权拒绝或明确停机时停止相应重连。

[PageAvailability](../android/app/src/main/java/com/aisyle/tailnova/PageAvailability.java) 以成功读取模块状态为依据控制页面开放。已确认模块后的单纯超时仍允许访问独立绕行管理入口。偏好更新只提交目标字段；[ControlMutation](../android/app/src/main/java/com/aisyle/tailnova/ControlMutation.java) 保留待确认状态，失败时恢复确认值。登录由 LocalAPI 授权事件驱动。连接状态来自 Tailscale，不额外探测网络健康。

### 发送与接收

- 发送页同时支持多个在线目标，文件和文本共用所选设备。[SendService](../android/app/src/main/java/com/aisyle/tailnova/SendService.java) 仅在用户发起发送时运行 dataSync 前台服务，持有任务、URI 读取授权和唤醒锁；Activity 退出不会中断当前任务，完成后释放资源。应用不自动恢复中断的发送。
- [Stage](../android/app/src/main/java/com/aisyle/tailnova/Stage.java) 对单目标、已知长度内容直接发送；多目标或未知长度内容暂存一次，SAF 文件夹打包 ZIP，剪贴板图片转 PNG。缓存随任务或不再使用的输入释放。[核心文件接口](../tools/android/core/bridge/file_android.go) 按节点 ID 校验目标，使用 Taildrop 通知提供进度，LocalAPI HTTP 响应确认完成。
- 文本通过 [ClipSubmit](../android/app/src/main/java/com/aisyle/tailnova/ClipSubmit.java) 和 [ClipBatch](../android/app/src/main/java/com/aisyle/tailnova/ClipBatch.java) 依次提交独立任务 ID；入队或完成回执丢失时关闭旧通道并查询原 ID，不重复提交正文。核心排队容量为 8 个任务（含执行中），保留有界的近期结果及取消记录。文件和文本均使用独立 TN1 取消请求；取消不能撤回已确认送达的内容。
- [收件实现](../tools/android/core/bridge/delivery_android.go) 将模块专用 incoming 目录中的完整文件与 LocalAPI 等待文件导出至校验过的接收目录；新文件优先无覆盖重命名，必要时流式复制，成功导出后删除源。核心就绪、文件事件及 90 秒补扫触发收件；公开接收目录不作为扫描或暂存目录。导出完成后按需启动 [ReceiveNotifier](../android/app/src/main/java/com/aisyle/tailnova/ReceiveNotifier.java)。

### 设备配置

Android 支持出口节点、子网路由、DNS、入站限制及 SSH、Web 客户端、无线 ADB 设置。绕行入口位于网络页，配置由 [config.go](../tools/android/core/bridge/config.go)、[policy_linux.go](../tools/android/core/bridge/policy_linux.go) 等实现解析和维护。规则匹配目的 IPv4/CIDR、协议、端口、出口接口及可选本机 IPv4 网段，网络事件与低频维护触发规则协调，不以网络状态触发核心重启。文件格式见[模块配置](DEVELOPMENT.md#模块配置)。

## 桌面端

### 共享层

[desktop/common/](../desktop/common/) 直接编入两端 CMake 工程；[desktop.cmake](../desktop/common/desktop.cmake) 统一同职责源文件及应用版本来源。平台文件名如 `app.cpp`、`core.cpp`、`localapi.cpp`、`receiver.cpp`、`queue.cpp` 分别对应命令分发、后台协调、核心接口、监听和发送队列。

| 公共模块 | 职责 |
| --- | --- |
| [status.cpp](../desktop/common/status.cpp)、[status-events.hpp](../desktop/common/status-events.hpp) | 状态与偏好 JSON、稳定设备身份、事件筛选；离线设备只用于界面展示，不进入在线传输授权表；出口节点列表独立筛选 |
| [protocol.cpp](../desktop/common/protocol.cpp)、[local_http.hpp](../desktop/common/local_http.hpp) | 文本协议、连接与身份复核；有界 LocalAPI HTTP 响应解析 |
| [jobs.hpp](../desktop/common/jobs.hpp)、[progress.cpp](../desktop/common/progress.cpp) | 一份负载对应多个接收者，文本与文件独立通道；共用 32 个接收目标及 128 MiB 负载预算（含执行中）；逐目标进度、取消和结果 |
| [files.cpp](../desktop/common/files.cpp)、[zip.cpp](../desktop/common/zip.cpp) | LocalAPI 文件流发送；普通文件已知长度，文件夹流式 ZIP，根据条目选择 STORE 或 DEFLATE；图片走 PNG；收件临时写入、同步、无覆盖发布，复核身份后删除核心副本 |
| [ui.hpp](../desktop/common/ui.hpp)、[workspace.hpp](../desktop/common/workspace.hpp)、[theme.hpp](../desktop/common/theme.hpp)、[clipboard.hpp](../desktop/common/clipboard.hpp) | 四页导航（主页、网络、共享、设置）、共享控件和交互定义、中英文案、语义色板、剪贴板读取优先级及大小限制 |

桌面发送支持「每次选择」和「按勾选」。勾选按账号与稳定节点 ID 保存（最多 32 台，含离线设备），临时选择不改变已保存目标；同一批次捕获一份剪贴板或文件路径列表，每个目标独立校验和发送。接收不受发送目标勾选限制。

后台接收器独立于 GUI 窗口：关闭设置窗口释放可见界面及其状态订阅，不关闭托盘、快捷键、发送任务或接收；退出客户端才停止桌面收发，核心系统服务独立运行。自动收件使用 LocalAPI 长等待，不维持常驻收件 CLI；失败按 10、20、40、60 秒退避，成功或配置变更后重置。网络、服务及桌面会话事件驱动监听重绑。

### 平台适配与核心隔离

| | Windows | Linux |
| --- | --- | --- |
| 自带服务 | `TailNovaCore`（SCM） | `tailnova-core.service`（systemd） |
| 官方服务（仅监测） | `Tailscale` | `tailscaled.service` |
| 隧道接口 | TailNova 网卡 | `tailnova0` |
| LocalAPI | TailNova 专用受保护命名管道 | `/run/tailnova-core/tailscaled.sock` |
| 客户端配置 | HKCU 下 TailNova 配置 | XDG 配置目录下 `tailnova/config.ini` |
| 事件与交互 | SCM、地址变更、WTS 会话通知；Win32 托盘与全局快捷键 | systemd D-Bus、netlink、会话通知；GDK4 剪贴板、XDG GlobalShortcuts、StatusNotifierItem/DBusMenu |

Windows [core.cpp](../desktop/windows/core.cpp) 与 Linux [core.cpp](../desktop/linux/core.cpp) 协调后台收发；对应平台的 [Windows LocalAPI](../desktop/windows/localapi.cpp) 和 [Linux LocalAPI](../desktop/linux/localapi.cpp) 仅访问自带核心。Windows 的常驻 IPN 会话还负责维持登录用户的连接；Linux 独立系统服务不依赖 GUI。

[Windows 核心补丁](../desktop/windows/core-overlay.json) 和 [Linux 核心补丁](../desktop/linux/core-overlay.json) 从服务名、节点状态、LocalAPI、网卡、DNS、路由、防火墙规则等方面隔离官方核心。自带核心在启动和运行过程中监测官方服务实际活动状态；官方服务仍活动或无法安全确定状态时采取保护性停机。不会主动操作官方服务，也不因官方服务停止而自动恢复自身。两服务启动及网络配置均为异步，不能将该保护解释为绝无瞬时竞争。

[桌面绕行实现](../desktop/common/core-bypass.go) 将最多 16 个规范 IPv4/CIDR 保存到现有 profile Prefs，仅在使用未被管理员强制指定的出口节点时应用。保留 Tailnet、受保护地址、已接受子网路由和防泄漏策略；网络配置变化时重新验证，Linux 使用策略路由，Windows 使用隧道路由及 WFP 排除范围。不新增独立后台程序。

### Taildrive

桌面共享页展示本机 `drive:share`、远端 `drive:access` 权限及本机共享列表，未知权限不视为未开通。Windows [taildrive.cpp](../desktop/windows/taildrive.cpp)、Linux [taildrive.py](../desktop/linux/taildrive.py) 通过私有 LocalAPI 读写共享，使用系统目录选择器；新建、重命名及停止共享前复核账号、权限、目标路径和当前共享记录。停止共享不删除本地文件。

Windows 由托盘按实际 IPN 共享事件启动 [core-drive.go](../desktop/windows/core-drive.go) 中的普通用户 WebDAV 文件服务；随机回环端口和密钥注册绑定当前用户、账号及 IPN 会话，使用 Job Object 回收子进程。退出托盘、有效桌面会话失效、账号切换或最后一项共享撤销时停止旧服务。Linux 使用核心的上游共享文件服务；共享页按需运行非 Root 配置助手，关闭页面后不保留空闲助手。

三端远端访问入口均只复制上游 WebDAV 地址 `http://100.100.100.100:8080/`，由外部 WebDAV 客户端访问。实际读写权限由 Tailnet 策略决定；Android 不发布本地文件夹。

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

桌面锁屏期间在当前会话内存暂存最新一条文本；解锁时复核节点身份及核心后写入。接收器退出或身份失效即丢弃待写文本。Windows 非活动会话不能正常接收。

Android 由 [clipboard_android.go](../tools/android/core/bridge/clipboard_android.go) 按需调用 Java 剪贴板桥，在主用户可用时尝试系统写入。锁屏写入后，[ClipRefresh](../android/app/src/module/java/com/aisyle/tailnova/ClipRefresh.java) 最多保留最新一条 120 秒，优先监听解锁事件并作有界检查；确认网络权限和原剪贴板标记后至多补写一次。系统校验与写入不是原子操作，仍可能覆盖并发复制的内容。
