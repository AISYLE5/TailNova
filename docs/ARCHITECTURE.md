# TailNova 架构

[使用说明](../README.md) · [开发指南](DEVELOPMENT.md)

安装、启动、更新和回滚均要求定制核心 `TailNova-ABI-4`。Android 本地控制协议为 `TN4`。

## 组件与进程

| 组件 | 技术栈 | 职责 |
| --- | --- | --- |
| Android APK | Java 11 语言级别、平台 Views / XML、ART、AAPT2、发布版使用 R8 | 只在界面或系统文件访问需要时运行。前台订阅状态，按节点更新列表。保留分享入口和 DocumentsProvider |
| Root 生命周期 | NDK C++20、Bionic、RAII、epoll、signalfd、inotify、timerfd | 单线程父进程直接托管 tailscaled，负责启动、停机、崩溃恢复、升级交接。Shell 限于安装、卸载、引导 |
| Android 系统剪贴板 | 小型 Java DEX、app_process、Android Binder | 按需校验系统状态和写入剪贴板。Go 核心负责网络监听、队列和节点校验 |
| Windows | C++20、Win32、COM / OLE、Direct2D、DirectWrite、WIC、Winsock | 随包安装 Tailscale 核心及 CLI。GUI 窗口按需创建，后台接收器托管全局快捷键、托盘菜单、剪贴板监听与自动收件；界面与 Linux 保持一致 |
| Linux | C++20、GTK4/libadwaita、GIO/D-Bus、LocalAPI、内置 CLI、zlib | 随包安装 Tailscale 核心及 CLI。单实例客户端在后台监听当前后端的隧道地址和 43821 端口，按需执行传输；XDG 门户管理全局快捷键，StatusNotifierItem 提供托盘菜单 |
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
        Client["C++ TailNova · 每会话一实例"] <-->|"当前后端受保护的 LocalAPI 管道"| Service["内置 Tailscale 核心服务"]
    end
    subgraph Linux["Linux 桌面"]
        LClient["C++ TailNova · 单实例"] <-->|"当前后端 Unix LocalAPI 套接字"| LService["用户明确选择的官方或自带核心"]
        LPortal["XDG Portal / 托盘"] <-->|"快捷键、菜单"| LClient
    end
    Client <-->|"TCP 43821 文本"| LClient
    Service <-->|"Taildrop 文件"| LService
    Core <-->|"Taildrop 文件"| Service
    Core <-->|"隧道内 TCP 43821 文本"| Client
    Core <-->|"Taildrop 文件"| LService
    Core <-->|"隧道内 TCP 43821 文本"| LClient
```

Android 在线空闲时，模块保留 `tn-guard` 与 `tailscaled`。独立父进程能在核心崩溃后恢复服务，手动停机时尊重用户开关。Windows GUI 窗口按需存在，后台接收器在其生命周期内保持托盘图标、快捷键、剪贴板监听和收件线程；关闭窗口只销毁 GUI，退出或 `--quit` 才停止接收器。Linux 客户端使用 GLib 主循环；后台启动不创建设置窗口，关闭设置时释放 GTK 窗口及状态订阅，独立发送/进度窗口不受影响。发送线程按需启动，队列清空后退出。两端自动收件使用 LocalAPI 长等待，不再启动常驻 CLI 子进程；服务、会话与接口变更驱动重绑。仅可见设置窗口订阅状态；共享页仅在当前可见时按需检查权限及本机共享目录；远程访问仅复制固定 WebDAV 地址。系统线程池、官方服务、传输任务、临时 Root 命令与系统缓存的 APK 进程另计。

## 关键路径

### Android 界面和传输

- [主界面](../android/app/src/main/java/com/aisyle/tailnova/MainActivity.java)使用平台控件、系统字体和 iOS 风格分组。页面按需创建，设备列表复用行视图。
- [状态监视](../android/app/src/main/java/com/aisyle/tailnova/StatusMonitor.java)在前台通过单条 Root 通道接收核心推送的完整快照。核心按 300 毫秒窗口合并事件，忽略不影响界面的重复快照，界面仅更新变化的组件；网络状态相同且仍有效时复用最近 15 秒内的健康检查结果，监督进程仍实际探测。断线后按 2 至 60 秒退避重连。服务已停止、Root 授权被拒或界面退出前台时停止重试。外部启动服务后下拉刷新或重新进入界面。
- [文件发送](../android/app/src/main/java/com/aisyle/tailnova/Stage.java)对单目标、已知长度的内容直接发送。多目标或未知长度的内容只暂存一次；SAF 选定的文件夹打包为 ZIP，剪贴板图片编码为 PNG 文件，均由核心按稳定节点 ID 校验并调用 LocalAPI。正文开始传输后，丢失回执不会触发自动重发。

### Root 生命周期和网络核心

- [启动脚本](../android/module/service.sh)直接启动[原生监督进程](../android/guard/guard.cpp)。通过 Bionic 属性通知等待系统启动完成，再由单线程通过 epoll 等待子进程退出、控制请求、目录事件和定时器。目录补扫复用启动和健康检查，空队列跳过收件命令。
- [移植脚本](../tools/android/core/port-android.sh)给上游 Go 核心应用[平台补丁](../tools/android/core/patches/android-core.patch)，并[编入桥接与绕行代码](../tools/android/core/embed.py)。复用现有网络监控、隧道状态、Taildrop 和路由逻辑，避免再维护一个网络节点。Android 绕行配置只在独立管理页读取，不给主网络页增加列表或后台查询。
- [核心桥接](../tools/android/core/bridge/)通过本地 Unix 套接字提供状态、文件和文本接口。TCP 43821 绑定隧道 IPv4 和 `tailscale0`。登录通过 LocalAPI 订阅授权事件，登录链接只保留在内存中。偏好更新仅提交指定字段。需要访问 Android 系统剪贴板时才启动 Java 桥；锁屏刷新优先订阅系统解锁事件，不支持时才有限频率检查。绕行规则与 DNS 配置仅在有效配置变化时更新，监督进程仍定期检查并修复偏差。每次发送通过一个二进制通道返回入队和完成结果，回执丢失时只按任务 ID 查询。
- [模块安装器](../android/module/customize.sh)在替换程序前停止旧服务、检查旧进程归属并备份模块文件。APK 通过可复用的原生会话传输带长度的参数帧。运行中的核心直接响应控制请求，停机时按需执行同一套处理逻辑。核心更新由[按需运行的 Go 更新进程](../tools/android/core/bridge/update_android.go)单独管理。双栈 DNS、SSH 身份检查与更新回滚仍需专项真机验收。

### 桌面共享层

两端同一职责的模块使用相同文件名，由[桌面构建清单](../desktop/common/desktop.cmake)统一列出。例如，`app.cpp` 负责命令分发，`core.cpp` 协调后台任务，`socket.cpp` 适配系统套接字。平台专属功能单独列在各自的构建文件里。

[desktop/common](../desktop/common/) 由两端的 CMake 工程直接编译。[状态解析](../desktop/common/status.cpp)统一筛选同账号、无标签、在线的 Windows、Linux 和 Android 对端，排除本机。[剪贴板协议](../desktop/common/protocol.cpp)负责绑定本机 Tailscale 地址、套接字读写、握手、长度与 UTF-8 校验、接收前身份复核，并区分已接收与已写入回执。三个平台之间及同平台设备均可互传。活动桌面锁屏时仍接收文本，在内存中只保留最新一条，解锁后复核接收账号和内核再写入剪贴板。

[任务队列](../desktop/common/jobs.hpp)统一计算两条独立文本/文件通道的总任务数和内存容量，计入正在传输的任务。[文件发送](../desktop/common/files.cpp)从当前后端状态校验目标后直接向 LocalAPI 写入文件流，普通文件使用已知长度，图片和[流式 ZIP](../desktop/common/zip.cpp)无需暂存；已压缩或不可有效压缩的条目使用 STORE，其余使用 DEFLATE。先校验原生 PNG，尽量保留原始编码。收件以临时文件写入、同步、原子无覆盖发布并再次确认身份后删除核心副本。两端共用有界 HTTP 流式解析、进度合并与状态事件筛选。平台层负责文件、套接字与管道、网络接口、系统剪贴板和界面。

[共享界面定义](../desktop/common/ui.hpp)控制状态栏、设置卡片、控件顺序、主要尺寸、中英文文案和托盘命令。[设备列表](../desktop/common/ui.cpp)统一生成连接状态、在线数量和设备标签。默认设备列表允许「每次询问」和已保存的离线项，临时发送列表只显示在线设备。临时选择仅用于当前任务。两端窗口均可缩放，共用默认宽度、最小内容尺寸、页边距和内容宽度上限。宽屏下内容居中，高度不足时可纵向滚动。Windows 用 Direct2D 绘制并处理命中测试，Linux 用 GTK4 原生控件按主题调整高度。

桌面自带核心的绕行规则通过现有 profile Prefs 保存，网络页只显示配置状态。规则仅在使用非管理员强制指定的出口节点时应用；核心验证目的 IPv4 范围和 Tailnet 路由冲突，Linux 复用策略路由 throw，Windows 复用隧道路由与 WFP 排除范围，保留默认路由防泄漏意图，不新增后台程序。

[桌面基础定义](../desktop/common/base.hpp)提供命令行选项、默认快捷键和按键显示格式。[剪贴板规则](../desktop/common/clipboard.hpp)规定文件、图片、文本的读取优先级和内容限制。系统剪贴板对象、快捷键注册、配置持久化和桌面会话通知由平台负责。

### Windows 客户端

- [状态查询](../desktop/windows/localapi.cpp)访问明确选定核心的受保护管道。GUI 状态订阅只在设置窗口可见时启用，合并 IPN 事件，服务变化由 [SCM 通知](../desktop/windows/backend-events.hpp)驱动；保持连接所需的后台 IPN 会话独立存在。旧官方核心不支持新版通知时采取兼容回退。
- [后台接收器与托盘](../desktop/windows/core.cpp)由 GUI 启动并按需重建，承载全局快捷键、托盘菜单（打开、发送剪贴板、退出）、剪贴板监听和自动收件。窗口关闭后接收器继续运行，托盘可重新打开窗口。

  自带核心的 Taildrive 文件服务由同一托盘根据真实 IPN 共享快照按需启动：普通用户子命令复用上游 WebDAV FileServer，随机本机回环端口和密钥经私有 LocalAPI 注册并绑定当前用户、账号及 IPN 会话，账号更换先撤销旧注册；共享变更动态更新，最后一个共享撤销或核心、活动桌面会话失效即退出。子进程由独立 Job Object 回收；官方核心交由官方客户端管理，不抢占其地址。
- [界面与交互](../desktop/windows/ui.cpp)使用与 Linux 相同的状态栏和设置卡片。设置窗口没有发送按钮；快捷键、托盘或命令行可以直接发起发送。
- [发送队列](../desktop/windows/queue.cpp)使用共享队列的文件和文本通道。[文件夹](../desktop/windows/archive.cpp)以 ZIP 流发送。文本授权、锁屏和超时行为见[剪贴板直传](DEVELOPMENT.md#剪贴板直传)。

### Linux 客户端

- [LocalAPI 和接口发现](../desktop/linux/localapi.cpp)根据 systemd 服务状态使用官方或自带内核的 Unix 套接字，[平台模块](../desktop/linux/platform.cpp)检查对应的 `tailscale0` 或 `tailnova0` 状态和 `100.64.0.0/10` 地址。文件路径、配置和自动启动项使用 XDG 目录。
- [传输适配](../desktop/linux/transport.cpp)直接流式读写当前后端的 Unix LocalAPI 套接字；无需收发 CLI。[监听器](../desktop/linux/receiver.cpp)仅在相关 netlink 地址、服务或会话变化时重绑，监听失败后退避重试。服务状态由 systemd D-Bus 属性通知驱动。
- [剪贴板](../desktop/linux/clipboard.cpp)通过 GDK4 读取文本、图片或文件列表；接收线程把写入请求交给 GLib 主循环。全局快捷键来自 XDG `GlobalShortcuts` 门户，托盘通过 StatusNotifierItem/DBusMenu 暴露操作。
- [核心与界面](../desktop/linux/core.cpp)维护共享发送队列、自动收件和设置；[界面](../desktop/linux/ui.cpp)使用 GTK4/libadwaita，按需创建、销毁设置窗口。Taildrive 读写使用当前后端 LocalAPI JSON 而非解析命令行表格；共享页隐藏时释放空闲助手，但保留尚未完成的编辑或写入。远程共享页仅复制 WebDAV 地址，不运行远程浏览或挂载助手。「每次询问」使用独立的设备选择窗口，不会打开设置窗口。用法见[桌面客户端说明](../desktop/README.md#发送与接收)。
