# TailBridge 架构与性能验证

[使用说明](../README.md) · [开发指南](DEVELOPMENT.md) · [重构前的评估](BASELINE.md)

本文描述当前源码和使用配套 ARM64 核心的本地构建。完整模块可以打包不同版本的核心，部署后请按[运行检查](DEVELOPMENT.md#运行检查)确认设备实际启用的功能。

## 组件与进程

| 组件 | 技术栈 | 职责 |
| --- | --- | --- |
| Android APK | Java 11 语言级别、平台 Views / XML、ART、AAPT2、发布版使用 R8 | 只在界面或系统文件访问需要时运行。前台订阅状态，按节点更新列表。保留分享入口和 DocumentsProvider |
| Root 生命周期 | NDK C++20、Bionic、RAII、epoll、signalfd、inotify、timerfd | 单线程父进程直接托管 tailscaled，负责启动、停机、崩溃恢复、升级交接。Shell 限于安装、卸载、引导及低频维护 |
| Android 系统剪贴板 | 小型 Java DEX、app_process、Android Binder | 按需校验系统状态和写入剪贴板。Go 核心负责网络监听、队列和节点校验 |
| Windows | C++20、Win32、COM / OLE、Direct2D、DirectWrite、WIC、Winsock | 保留官方 Tailscale。TailBridge 每会话一个接收实例，消息驱动，按需执行传输与绘制 |
| 网络核心与绕行 | 上游 Go tailscaled、系统 TUN、Linux 策略路由、现有 netmon 与 Taildrop | 在核心内处理网络事件和绕行规则，普通数据包不经过独立代理 |

```mermaid
flowchart TB
    subgraph Phone["Android"]
        App["Java APK · 按需"] <-->|"su 授权的控制会话"| Guard["C++ 父进程 · 常驻"]
        Guard <-->|"启停、退出、就绪"| Core["Go tailscaled · 运行时常驻"]
        App <-->|"已授权的状态与传输通道"| Core
        Core <-->|"系统校验与写入"| Clip["Java 剪贴板桥 · 按需"]
        Core <-->|"路由与数据包"| Tun["系统 TUN"]
    end
    subgraph PC["Windows"]
        Client["C++ TailBridge · 每会话一实例"] <-->|"受保护管道或官方 CLI"| Service["官方 Tailscale 服务"]
    end
    Core <-->|"Taildrop 文件"| Service
    Core <-->|"隧道内 TCP 43821 文本"| Client
```

Android 在线空闲时，模块保留 `tb-guard` 与 `tailscaled`。独立父进程能在核心崩溃后恢复服务，手动停机时尊重用户开关。Windows 的两个长期自建线程分别负责消息循环和 OLE 拖放。系统线程池、官方服务、传输任务、临时 Root 命令与系统缓存的 APK 进程另计。

## 关键路径与兼容性

### Android 界面和传输

- [主界面](../android/app/src/main/java/com/paras/tailbridge/MainActivity.java)使用平台控件、系统字体和 iOS 风格分组。页面按需创建，设备列表复用行视图。
- [状态监视](../android/app/src/main/java/com/paras/tailbridge/StatusMonitor.java)在前台订阅事件，合并短时间内的通知。订阅期间每 120 秒校准一次，订阅不可用时每 15 秒刷新。退出前台后停止订阅和定时刷新。
- [文件发送](../android/app/src/main/java/com/paras/tailbridge/Stage.java)在目标有稳定节点 ID、文件长度已知且核心支持时流式发送单文件。多文件或未知长度使用暂存。正文开始传输后，丢失回执不会触发自动重发。

### Root 生命周期和网络核心

- [启动脚本](../android/module/tailscale/scripts/start.sh)通过 [keepalive.sh](../android/module/tailscale/scripts/keepalive.sh)启动[原生监督进程](../android/guard/guard.cpp)。单线程通过 epoll 等待子进程退出、控制请求、目录事件和定时器。保留低频健康检查与目录补扫，空队列跳过收件命令。
- [移植脚本](../tools/daemon/port-android.sh)给上游 Go 核心应用[平台补丁](../tools/daemon/patches/android-core.patch)，并[编入桥接与绕行代码](../tools/daemon/embed.py)。复用现有网络监控、隧道状态、Taildrop 和路由逻辑，避免再维护一个网络节点。其他选型的取舍见[原始评估](BASELINE.md#为什么继续选择-go)。
- [核心桥接](../tools/daemon/bridge/)通过本地 Unix 套接字提供状态、文件和文本接口。TCP 43821 绑定隧道 IPv4 和 `tailscale0`。需要访问 Android 系统剪贴板时才启动 Java 桥。旧核心保留 CLI、独立绕行工具和 Java 常驻接收服务，进程数可能不同。
- [模块安装器](../android/module/customize.sh)在替换程序前停止旧服务、检查旧进程归属并备份模块文件。核心更新由[更新脚本](../android/module/tailscale/scripts/tailscaled.update)单独管理。双栈 DNS、SSH 身份检查与更新回滚仍需专项真机验收。

### Windows 客户端

- [状态查询](../desktop/windows/Native/localapi.cpp)优先访问官方服务的受保护管道。只读查询失败时，在剩余时限内回退到官方 CLI。
- [主循环](../desktop/windows/Native/app.cpp)等待窗口消息和网络事件。[托盘拖放](../desktop/windows/Native/tray.cpp)使用输入和窗口事件，远程桌面或事件不可用时保留定时检查。
- [发送队列](../desktop/windows/Native/queue.hpp)分别管理文件和文本，计入正在发送的任务。[文件夹](../desktop/windows/Native/archive.cpp)以 ZIP 流发送。文本授权、锁屏和超时行为见[剪贴板直传](DEVELOPMENT.md#剪贴板直传)。

## 本地验证

### 构建体积

下表单位为字节。基线来自[旧版产物](BASELINE.md#发布体积)，新版为本地签名和打包结果。版本号相同，区分构建时请核对随包的 SHA-256 清单。

| 产物 | 重构前 | 重构后 |
| --- | ---: | ---: |
| APK | 274,584 | 151,279 |
| Windows EXE | 395,264 | 399,360 |
| 精简模块 | 1,592,817 | 1,483,583 |
| 完整模块 | 12,206,812 | 12,156,268 |
| ARM64 核心 | 28,901,670 | 29,032,742 |

### ARM64 真机抽样

Android 17、KernelSU，USB 连接。通过进程树、`/proc` 和 `dumpsys meminfo` 记录模块进程。APK 未主动启动。表中 PSS 是系统报告的 TOTAL PSS 之和，包含该系统计入的交换内存。短命命令不计入常驻样本。

| 状态 | 常驻进程 | 线程 | TOTAL PSS 合计（KiB） |
| --- | ---: | ---: | ---: |
| 升级前，熄屏，控制连接异常 | 4 | 71 | 115,653 |
| 升级后，亮屏，在线无传输 | 2 | 15 | 50,598 |

新版样本中监督进程 1 个线程、646 KiB，核心 14 个线程、49,952 KiB。TCP 43821 由核心持有。初次启动时控制服务器不可达，网络切换后同一进程自动恢复 Running，2 个本机地址、3 个对端、无健康告警。同账号在线对端单次隧道探测往返 52 ms。两次采样的网络、屏幕、进程运行时长和交换状态不同，不能据此推算稳态节电或内存降幅。

### Windows 状态查询

第一阶段在 Windows 主机上单独链接原生管道读取与解析代码，预热一次后连续查询 30 次，无 CLI 回退。P50 为 0.246 ms，P95 为 0.367 ms。计时使用 QueryPerformanceCounter。该结果只反映 C++ 读取和解析路径，不与[基线的 PowerShell 测量](BASELINE.md#windows-状态查询实测)直接计算加速比。

### 本次验证范围

本地通过 Android JVM、模块脚本、jq 网络模拟、Go 桥接协议竞态测试、绕行配置测试和 Windows 原生互操作测试。Windows 测试覆盖 Java 回环、OLE、ZIP、WIC 和 24 种 Direct2D 预览。ARM64 真机隔离测试覆盖崩溃恢复、文件替换、停机和禁用恢复。安装后核对签名与文件、父子进程、状态快照、订阅握手、绕行查询、剪贴板服务归属和隧道连通性。

未执行整机重启、真实跨设备文件与剪贴板写入、完整界面验收、Linux 网络命名空间测试和长时间功耗对照。Linux 监督进程测试已接入 CI，本机未运行。

## 复测方法

- **空闲。** 同一设备、系统、账号规模、网络和电量区间，交替跑基线与候选版。建议预热 5 分钟，每轮静置 30 分钟，至少 3 轮，另测数小时熄屏。分别测关闭、在线无流量、启用绕行、断网和网络切换。Windows 加测仅运行官方服务和鼠标持续移动。记录 CPU 毫秒/小时、上下文切换、定时器、实际唤醒、网络与磁盘字节、派生进程数、线程峰值和能量。探针本身不能高频唤醒设备。
- **资源。** Android 用 Perfetto、dumpsys meminfo、smaps_rollup 和[功耗分析](https://developer.android.com/topic/performance/power/setup-battery-historian)或外接功率计，汇总父进程、daemon、APK、ART、su 和短命子进程。Windows 用 [WPR / WPA](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/windows-performance-recorder) 记录 CPU、调度、进程和 I/O，分开统计 Private Bytes 与私有工作集。分别报告启动、稳态、峰值和传输后回落，避免相加共享 RSS。
- **速度与界面。** 冷、热启动各至少 30 次，分报 P50 / P95。Android 按 [TTID 和 TTFD](https://developer.android.com/topic/performance/issues/launch-time)区分首帧与可操作时间，另测首次 Root 授权及隧道上线。测 5 / 50 / 500 节点时的滚动、手势、内存和掉帧。Windows 测启动到热键可用、打开设置到列表可选、托盘定位、首条文本与连续发送。界面覆盖中英文、深浅色、系统字体缩放、键盘和读屏。
- **传输与故障。** 直连、DERP 分开测，记录有效吞吐、CPU 时间/GiB、能量/GiB、文本 P95 和大文件并发下的响应。覆盖 1 B 与 256 KiB 文本、图片、大批小文件、超过 4 GiB 的目录、空间不足、重名、重启、切账号、首次解锁、锁屏、手动停止、路由漂移、网卡同 IP 换索引、更新中断和回滚。Android 至少覆盖 API 26 与当前支持的新系统、Magisk 和 KernelSU，Windows 覆盖 10 与 11、不同 DPI 及 Explorer 重启。

先要求兼容和稳定性用例通过。比较性能时，若差异落在重复测量波动内，保留更简单的方案。若省内存却增加空闲耗电，或压缩进程数却恶化首条消息响应，保留独立的测量结果和回退选择。
