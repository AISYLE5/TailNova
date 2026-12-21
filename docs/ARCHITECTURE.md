# TailNova 架构与性能验证

[使用说明](../README.md) · [开发指南](DEVELOPMENT.md)

安装、启动、更新和回滚均要求定制核心 `TailNova-ABI-4`。Android 本地控制协议为 `TN4`。

## 组件与进程

| 组件 | 技术栈 | 职责 |
| --- | --- | --- |
| Android APK | Java 11 语言级别、平台 Views / XML、ART、AAPT2、发布版使用 R8 | 只在界面或系统文件访问需要时运行。前台订阅状态，按节点更新列表。保留分享入口和 DocumentsProvider |
| Root 生命周期 | NDK C++20、Bionic、RAII、epoll、signalfd、inotify、timerfd | 单线程父进程直接托管 tailscaled，负责启动、停机、崩溃恢复、升级交接。Shell 限于安装、卸载、引导 |
| Android 系统剪贴板 | 小型 Java DEX、app_process、Android Binder | 按需校验系统状态和写入剪贴板。Go 核心负责网络监听、队列和节点校验 |
| Windows | C++20、Win32、COM / OLE、Direct2D、DirectWrite、WIC、Winsock | 保留官方 Tailscale。TailNova 每会话一个接收实例，消息驱动，按需执行传输与绘制 |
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
        Client["C++ TailNova · 每会话一实例"] <-->|"受保护管道或官方 CLI"| Service["官方 Tailscale 服务"]
    end
    Core <-->|"Taildrop 文件"| Service
    Core <-->|"隧道内 TCP 43821 文本"| Client
```

Android 在线空闲时，模块保留 `tb-guard` 与 `tailscaled`。独立父进程能在核心崩溃后恢复服务，手动停机时尊重用户开关。Windows 的两个长期自建线程分别负责消息循环和 OLE 拖放。系统线程池、官方服务、传输任务、临时 Root 命令与系统缓存的 APK 进程另计。

## 关键路径

### Android 界面和传输

- [主界面](../android/app/src/main/java/com/paras/tailbridge/MainActivity.java)使用平台控件、系统字体和 iOS 风格分组。页面按需创建，设备列表复用行视图。
- [状态监视](../android/app/src/main/java/com/paras/tailbridge/StatusMonitor.java)在前台通过单条 Root 通道接收核心推送的完整快照。核心按 300 毫秒窗口合并事件。断线后按 2 至 60 秒退避重连。服务已停止、Root 授权被拒或界面退出前台时停止重试。外部启动服务后下拉刷新或重新进入界面。
- [文件发送](../android/app/src/main/java/com/paras/tailbridge/Stage.java)对单目标、已知长度的内容直接发送。多目标或未知长度的内容只暂存一次，均由核心按稳定节点 ID 校验并调用 LocalAPI。正文开始传输后，丢失回执不会触发自动重发。

### Root 生命周期和网络核心

- [启动脚本](../android/module/service.sh)直接启动[原生监督进程](../android/guard/guard.cpp)。通过 Bionic 属性通知等待系统启动完成，再由单线程通过 epoll 等待子进程退出、控制请求、目录事件和定时器。目录补扫复用启动和健康检查，空队列跳过收件命令。
- [移植脚本](../tools/daemon/port-android.sh)给上游 Go 核心应用[平台补丁](../tools/daemon/patches/android-core.patch)，并[编入桥接与绕行代码](../tools/daemon/embed.py)。复用现有网络监控、隧道状态、Taildrop 和路由逻辑，避免再维护一个网络节点。
- [核心桥接](../tools/daemon/bridge/)通过本地 Unix 套接字提供状态、文件和文本接口。TCP 43821 绑定隧道 IPv4 和 `tailscale0`。登录通过 LocalAPI 订阅授权事件，登录链接只保留在内存中。偏好更新仅提交指定字段。需要访问 Android 系统剪贴板时才启动 Java 桥。每次发送通过一个二进制通道返回入队和完成结果，回执丢失时只按任务 ID 查询。
- [模块安装器](../android/module/customize.sh)在替换程序前停止旧服务、检查旧进程归属并备份模块文件。APK 通过可复用的原生会话传输带长度的参数帧。运行中的核心直接响应控制请求，停机时按需执行同一套处理逻辑。核心更新由[按需运行的 Go 更新进程](../tools/daemon/bridge/update_android.go)单独管理。双栈 DNS、SSH 身份检查与更新回滚仍需专项真机验收。

### Windows 客户端

- [状态查询](../desktop/windows/Native/localapi.cpp)只访问官方服务的受保护管道。官方 CLI 用于 Taildrop 文件传输。
- [主循环](../desktop/windows/Native/app.cpp)等待窗口消息和网络事件。[托盘拖放](../desktop/windows/Native/tray.cpp)由输入或系统拖放事件触发，仅在按下鼠标期间定时跟踪。远程桌面会话依赖系统拖放事件。
- [发送队列](../desktop/windows/Native/queue.hpp)分别管理文件和文本，计入正在发送的任务。[文件夹](../desktop/windows/Native/archive.cpp)以 ZIP 流发送。文本授权、锁屏和超时行为见[剪贴板直传](DEVELOPMENT.md#剪贴板直传)。

## 本地验证

### 剪贴板队列基准

Windows x64、Intel Core i7-14650HX、Go 1.27.5，使用同一台机器对两个版本分别执行三轮 BenchmarkClipboardFrame。每轮反复提交一条已存在的任务，正文为 256 KiB ASCII 文本。表中耗时取三轮中位数。

| 版本 | 单次耗时 | 单次堆分配 | 分配次数 |
| --- | ---: | ---: | ---: |
| 6a54681 | 8.601 µs | 260 B | 5 |
| TailNova ABI 3 | 8.797 µs | 0 B | 0 |

队列在确认任务 ID 未重复且有空位后才分配任务和完成通道。重复任务的堆分配已消除，耗时中位数增加约 2.3%。样本不足以判断稳定的速度差异。该测试复用输入帧，未覆盖读帧、新任务、网络或系统剪贴板，不能据此推算整机内存和功耗。

### 验证范围

本次验证包含 Windows 原生测试与回环互通、Go 主机竞态检测、Android JVM 测试、模块脚本模拟、Linux 文件碰撞处理和完整包隔离安装。隔离安装使用真实 ZIP 和安装脚本，模拟 ARM64 命令、系统权限、符号链接和包管理器。核心与桥接测试程序基于上游 v1.106.6 交叉编译。Linux 监督进程集成测试、Android 真机网络切换、后台功耗及 PSS 仍待测量。

### 复测方法

- 在同一台主机上运行 `go -C tools/daemon test -bench=ClipboardFrame -benchmem -count=3 ./bridge`。基准使用 256 KiB 文本和重复任务 ID，测量入队校验及去重，不包含进程、隧道或系统剪贴板耗时。
- 检查完整包和精简包的文件列表、核心标记、Binder DEX 和 APK 一致性，命令见[开发指南](DEVELOPMENT.md#运行测试)。
- 真机测量前关闭前台界面，等待传输、更新和锁屏刷新结束。固定屏幕状态、网络、账号和节点数，分别记录两个常驻进程的线程数、PSS、CPU 时间和唤醒次数。至少覆盖多个健康检查周期。不要用构建体积推算功耗。
- 监督进程通过同一个 epoll 等待健康响应、控制请求、子进程退出和目录变更。连续三次失败后，在更新锁允许时执行恢复。无法获取路由表时报告未知，避免误触发重启。私有收件完成由核心发出通知，目录补扫用于弥补丢失的通知。
