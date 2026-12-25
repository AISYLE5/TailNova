# TailNova 架构

[使用说明](../README.md) · [开发指南](DEVELOPMENT.md)

安装、启动、更新和回滚均要求定制核心 `TailNova-ABI-1`。Android 本地控制协议为 `TN1`。

## 组件与进程

| 组件 | 技术栈 | 职责 |
| --- | --- | --- |
| Android APK | Java 11 子集、平台 Views / XML、ART、AAPT2、R8 | 前台状态、设备列表、发送与系统设置操作；用原生存储文档 URI 打开接收目录；仅在发送期间启动临时前台服务 |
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
        LClient["C++ TailNova · 单实例"] <-->|"自带内核 Unix LocalAPI 套接字"| LService["TailNova 自带核心"]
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
- [状态监视](../android/app/src/main/java/com/aisyle/tailnova/StatusMonitor.java)在前台通过单条 Root 通道接收核心推送的完整快照。核心按 300 毫秒窗口合并事件，忽略不影响界面的重复快照，界面仅更新变化的组件。首次成功读取模块状态前只开放发送恢复页；模块或 Root 权限异常时重新禁用其他页面，已确认模块的单纯超时仍可通过独立绕行通道访问本机规则。连接状态来自 Tailscale 原生状态，本项目不自行检测隧道或网络健康。断线后按 2 至 60 秒退避重连。服务已停止、Root 授权被拒或界面退出前台时停止重试。外部启动服务后下拉刷新或重新进入界面。 普通状态变化和开关写入只原位更新已创建的网络、设置与系统控件；保留请求中的开关动画，失败按确认状态回退，不重建页面。纯黑模式仅更新背景色和系统栏，不重建 Activity。
- [文件发送](../android/app/src/main/java/com/aisyle/tailnova/Stage.java)对单目标、已知长度的内容直接发送。多目标或未知长度的内容只暂存一次；从其他应用接收的可读 SAF 文件夹树打包为 ZIP，整个目录共用一份 64 KiB 复制缓冲区，剪贴板图片编码为 PNG 文件，均由核心按稳定节点 ID 校验并调用 LocalAPI。暂存失败、页面销毁或发送结束均释放不再使用的缓存项，多目标暂存失败按受影响目标数统计。正文开始传输后，丢失回执不会触发自动重发。 [发送桥接](../tools/android/core/bridge/file_android.go)以唯一任务 ID 关联 Taildrop 原生传输通知，LocalAPI HTTP 响应才确认送达。TN1 cancel 使用独立 Root 通道取消正在执行的文件上下文或文本队列项；保留短期有界结果以处理取消先于提交的竞态，不自动重发。 [发送服务](../android/app/src/main/java/com/aisyle/tailnova/SendService.java)仅在手动发送期间以前台 dataSync 服务持有任务和 URI 读取权限，按 Taildrop 字节通知计算速率，通知栏复用取消令牌；界面退出不销毁任务，任务完成即释放唤醒锁并停止服务，不自动恢复或重发。 文本同样支持多设备选择，按接收设备依次提交独立任务 ID、记录各自回执，取消后不再提交后续设备；正文只捕获一次。

### Root 生命周期和网络核心

- [启动脚本](../android/module/service.sh)直接启动[原生监督进程](../android/guard/guard.cpp)。通过 Bionic 属性通知等待系统启动完成，再由单线程通过 epoll 等待子进程退出、控制请求、目录事件和定时器。启动、核心控制套接字发布、文件事件和原有低频收件补扫触发自动收件，空队列跳过收件命令；崩溃仅依据实际子进程退出进行有退避的恢复。按需分离的监督进程不保留启动管道的读端或重定向前的原始文件描述符。
- [移植脚本](../tools/android/core/port-android.sh)给上游 Go 核心应用[平台补丁](../tools/android/core/patches/android-core.patch)，并[编入桥接与绕行代码](../tools/android/core/embed.py)。复用现有网络监控、隧道状态、Taildrop 和路由逻辑，避免再维护一个网络节点。Android 绕行规则入口位于网络连接分组，配置只在打开管理页时读取，不给主网络页增加后台查询。
- [核心桥接](../tools/android/core/bridge/)通过本地 Unix 套接字提供状态、文件和文本接口。TCP 43821 绑定隧道 IPv4 和 `tailscale0`。登录通过 LocalAPI 订阅授权事件，登录链接只保留在内存中。偏好更新仅提交指定字段。需要访问 Android 系统剪贴板时才启动 Java 桥；锁屏刷新优先订阅系统解锁事件，不支持时才有限频率检查。绕行规则与 DNS 配置复用原先的网络事件与配置变更机制，监督进程原有低频定时器独立触发自有绕行规则维护与收件补扫，不探测网络或触发健康重启。每次发送通过一个二进制通道返回入队和完成结果，初始入队或最终回执丢失时均先关闭旧通道，只按任务 ID 查询。收件设置只有默认目录和用户选择的绝对路径两种状态，校验后原样保存，不保留历史别名或迁移线程。
- [模块安装器](../android/module/customize.sh)在替换程序前停止旧服务、检查旧进程归属并备份模块文件。APK 通过可复用的原生会话传输带长度的参数帧。运行中的核心直接响应控制请求，停机时按需执行同一套处理逻辑。核心更新由[按需运行的 Go 更新进程](../tools/android/core/bridge/update_android.go)单独管理。更新时仅确认替换核心已启动并发布控制套接字，启动失败才尝试恢复旧版；网络健康由 Tailscale 原生机制管理。双栈 DNS、SSH 身份检查与更新回滚仍需专项真机验收。

### 桌面共享层

两端同一职责的模块使用相同文件名，由[桌面构建清单](../desktop/common/desktop.cmake)统一列出。例如，`app.cpp` 负责命令分发，`core.cpp` 协调后台任务，`socket.cpp` 适配系统套接字。平台专属功能单独列在各自的构建文件里。

[desktop/common](../desktop/common/) 由两端的 CMake 工程直接编译。[状态解析](../desktop/common/status.cpp)统一筛选同账号、无标签的 Windows、Linux 和 Android 对端，排除本机。离线设备放在独立的展示列表中，不进入原有在线传输授权查找表。[剪贴板协议](../desktop/common/protocol.cpp)负责绑定本机 Tailscale 地址、套接字读写、握手、长度与 UTF-8 校验、接收前身份复核，并区分已接收与已写入回执。三个平台之间及同平台设备均可互传。活动桌面锁屏时仍接收文本，在内存中只保留最新一条，解锁后复核接收账号和内核再写入剪贴板。

[任务队列](../desktop/common/jobs.hpp)以唯一的接收者批次表示单目标与多目标任务，统一构造进度、计算两条独立文本/文件通道的总任务数和内存容量，计入正在传输的任务。Linux 先通过容量检查再创建空闲通道的工作线程。多设备发送只保存一份剪贴板快照（或文件路径列表），按收件人计入队列目标数；每个目标独立复核连接、取消和显示进度，单个失败不阻断后续目标。[文件发送](../desktop/common/files.cpp)从当前后端状态校验目标后直接向 LocalAPI 写入文件流，普通文件使用已知长度，图片和[流式 ZIP](../desktop/common/zip.cpp)无需暂存；已压缩或不可有效压缩的条目使用 STORE，其余使用 DEFLATE。先校验原生 PNG，尽量保留原始编码。收件以临时文件写入、同步、原子无覆盖发布并再次确认身份后删除核心副本。两端共用唯一的有界 HTTP 响应流式解析（状态 JSON、文件及其他 LocalAPI 请求），测试直接覆盖生产解析器；进度合并与状态事件筛选同样共享。收件失败按 10、20、40、60 秒退避，成功或接收配置变化时重置，不因服务可用但收件箱含无法安全导出的名称而反复快速查询。平台层负责文件、套接字与管道、网络接口、系统剪贴板和界面。

[共享界面定义](../desktop/common/ui.hpp)与 [workspace.hpp](../desktop/common/workspace.hpp) 统一四页导航、主页常用操作、设置卡片、控件顺序、响应式断点、主要尺寸、中英文文案和托盘命令；[theme.hpp](../desktop/common/theme.hpp) 定义两端深浅色语义色板。[设备列表](../desktop/common/ui.cpp)统一生成连接状态、在线数量和设备标签。主页在线/离线设备使用开关按稳定账号与节点 ID 勾选并持久保存，支持多台设备。发送方式独立保存：「每次选择」始终打开仅含在线设备的临时发送列表，临时选择仅用于当前任务；「按勾选」只发送给已勾选的稳定 ID，无勾选时提示。两种模式切换不改变设备开关。两端窗口均可缩放，窄窗口自动折叠侧栏，共用最小内容尺寸、页边距和内容宽度上限。宽屏下内容居中，高度不足时可纵向滚动。Windows 用 Direct2D 绘制并处理命中测试，Linux 用 GTK4 原生控件按主题调整高度。

桌面自带核心的绕行规则通过现有 profile Prefs 保存，网络页只显示配置状态。规则仅在使用非管理员强制指定的出口节点时应用；核心验证目的 IPv4 范围和 Tailnet 路由冲突，Linux 复用策略路由 throw，Windows 复用隧道路由与 WFP 排除范围，保留默认路由防泄漏意图，不新增后台程序。

[桌面基础定义](../desktop/common/base.hpp)提供命令行选项、默认快捷键和按键显示格式。[剪贴板规则](../desktop/common/clipboard.hpp)规定文件、图片、文本的读取优先级和内容限制。系统剪贴板对象、快捷键注册、配置持久化和桌面会话通知由平台负责。

### Windows 客户端

- [状态查询](../desktop/windows/localapi.cpp)访问自带内核的受保护管道。GUI 状态订阅只在设置窗口可见时启用，合并 IPN 事件，服务变化由 [SCM 通知](../desktop/windows/backend-events.hpp)驱动；保持连接所需的后台 IPN 会话独立存在。官方服务的 SCM 实际活动状态用于桌面警告及自带内核的启动/运行保护；已停止的官方服务无论启动类型如何都不判为当前冲突。自带核心 SCM 父进程在启动子进程前登记服务通知并复核状态，官方活动时优雅结束自身服务及子进程，避免失败重启，不对官方服务发控制指令。内核采用专属网卡 GUID、入站防火墙规则名称、NRPT 规则标识和 hosts 区段，避免启动和退出时清理官方资源。
- [后台接收器与托盘](../desktop/windows/core.cpp)由 GUI 启动并按需重建，承载全局快捷键、托盘菜单（打开、发送剪贴板、发送文件、接收目录、发送进度、退出）、剪贴板监听和自动收件。窗口关闭后接收器继续运行，托盘可重新打开窗口。

  自带核心的 Taildrive 文件服务由同一托盘根据真实 IPN 共享快照按需启动：普通用户子命令复用上游 WebDAV FileServer，随机本机回环端口和密钥经私有 LocalAPI 注册并绑定当前用户、账号及 IPN 会话，账号更换先撤销旧注册；共享变更动态更新，最后一个共享撤销或核心、活动桌面会话失效即退出。子进程由独立 Job Object 回收。
- [界面与交互](../desktop/windows/ui.cpp)使用 Direct2D、DirectWrite 和 Win32 原生焦点控件实现与 Linux 统一的四页导航、卡片、主题和快捷操作。主页和托盘复用后台发送入口；快捷键或命令行也可直接发起发送。共享配置和重命名在同一共享卡片内完成，目录选择使用系统文件夹选择器。应用自绘提示窗口复用 Direct2D/DirectWrite 的主题与 Win32 键盘焦点控件，更新器按需通过安装目录中的 GUI 和受限的标准输入管道显示提示，不建立常驻进程；系统文件选择器与 UAC 保持系统原生。
- [发送队列](../desktop/windows/queue.cpp)使用共享队列的文件和文本通道。[文件夹](../desktop/windows/archive.cpp)以 ZIP 流发送。文本授权、锁屏和超时行为见[剪贴板直传](DEVELOPMENT.md#剪贴板直传)。

### Linux 客户端

- [LocalAPI 和接口发现](../desktop/linux/localapi.cpp)使用自带内核的 Unix 套接字，[平台模块](../desktop/linux/platform.cpp)检查 `tailnova0` 状态和 `100.64.0.0/10` 地址。文件路径、配置和自动启动项使用 XDG 目录。现有桌面 systemd 事件订阅只根据官方服务的 ActiveState 实际活动值检测冲突，不把 UnitFileState 已启用视为当前冲突。自带守护进程自身在网络初始化前监听官方服务事件，官方活动时取消自身运行上下文并以预期退出状态停止，systemd 不因冲突重启；不启动或停止官方服务，不依赖桌面窗口或接收器。Linux 路由表、策略优先级、fwmark、netfilter 链和 DNS 备份/记录使用 TailNova 专属标识；冲突清理不会因共享标识删除官方规则。操作系统服务通知和网络配置仍是异步的，无法保证两个服务启动竞争时没有任何瞬时重叠。
- [传输适配](../desktop/linux/transport.cpp)直接流式读写当前后端的 Unix LocalAPI 套接字；无需收发 CLI。[监听器](../desktop/linux/receiver.cpp)仅在相关 netlink 地址、服务或会话变化时重绑，监听失败后退避重试。服务状态由 systemd D-Bus 属性通知驱动。
- [剪贴板](../desktop/linux/clipboard.cpp)通过 GDK4 读取文本、图片或文件列表；接收线程把写入请求交给 GLib 主循环。全局快捷键来自 XDG `GlobalShortcuts` 门户，托盘通过 StatusNotifierItem/DBusMenu 暴露操作。
- [核心与界面](../desktop/linux/core.cpp)维护共享发送队列、自动收件和设置；[界面](../desktop/linux/ui.cpp)使用 GTK4/libadwaita，按需创建、销毁设置窗口。Taildrive 读写使用自带内核 LocalAPI JSON 而非解析命令行表格；共享页隐藏时释放空闲助手，但保留尚未完成的编辑或写入。同一共享板块按权限显示本机目录列表与独立可复制的只读 WebDAV 地址，不运行远程浏览或挂载助手。文件夹行直接提供重命名和停止共享；停止共享无二次确认，仍在执行前重新验证当前账号、权限与共享路径，不删除本地文件；新建共享在系统目录选择后于同一共享卡片内填写名称、核对路径及访问权限说明，再点击开始共享；重命名同样在本页完成，不另开配置或确认窗口。每次选择模式使用临时设备选择器，按需保留 Wayland 剪贴板激活表面。用法见[桌面客户端说明](../desktop/README.md#发送与接收)。
