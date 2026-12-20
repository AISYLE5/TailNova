# TailBridge 架构评估与性能基线

审查基线为 `10de62c`，覆盖 Android APK、Magisk / KernelSU 模块、Windows 原生客户端与可选脚本，以及仓库维护的 Tailscale 构建、移植补丁和绕行代码。下文的基线数据和问题描述对应该版本。当前操作方式见[开发指南](DEVELOPMENT.md)。

## 首批实现进度

| 组件 | 已落地 | 后续工作 |
| --- | --- | --- |
| APK | iOS 风格分组、系统字体、按批次独立的文件发送会话。超时按模块文件大小公式加 30 秒，丢失回复不自动重发。测试包 175,855 字节 | 真机界面、状态订阅、增量列表和文件描述符传输 |
| Root 与绕行 | 保留开机拉取和定期目录补扫。空队列不再定期派生收件进程，停机与禁用时不调度新收件任务。每轮绕行按接口复用地址查询 | 原生父进程、按需 ART、Go 核心整合与 DNS 修复 |
| Windows | [原生管道查询](../desktop/windows/Native/localapi.cpp)、只读 CLI 兼容回退、文本查询共享截止时间、发送线程按需启动、设置窗口查询完成通知、拖放临近时才初始化 UI Automation。测试版 397,312 字节 | 目前仍有主线程、拖放和接收三个长期自建线程。尚保留 60 ms 鼠标检查，待验证不同拖放来源后再替换 |

在上述 Windows 主机上单独链接原生管道读取与解析代码，预热一次后连续查询 30 次，无 CLI 回退。P50 为 0.246 ms，P95 为 0.367 ms。计时使用 QueryPerformanceCounter。该结果只反映 C++ 读取和解析路径，不与下文的 PowerShell 测量直接计算加速比。

## 选型结论

优先消除空闲时重复启动的进程、定时检查和整份状态转换。保留独立故障恢复、系统授权与原生界面。选择依据是相同功能下的运行代价、可靠性与兼容性，开发和重写成本不计入排序。

| 组件 | 首选语言与技术栈 | 推荐边界 |
| --- | --- | --- |
| Android APK | Java 11 语言级别、平台 Views / XML、ART、AAPT2、发布版试用 R8 | 只在界面或系统文件访问需要时运行。前台订阅状态，按节点更新列表。保留分享入口和 DocumentsProvider |
| Root 生命周期 | NDK C++20、Bionic、RAII、epoll、signalfd、inotify、timerfd | 单线程父进程直接托管 tailscaled，负责启动、停机、崩溃恢复、升级交接。Shell 限于安装、卸载、引导及低频维护 |
| Android 系统剪贴板 | 小型 Java DEX、app_process、Android Binder | 只在需要系统校验或写入时启动，短时复用。网络监听、队列和节点校验移到已有 Go 进程 |
| Windows | C++20、Win32、COM / OLE、Direct2D、DirectWrite、WIC、Winsock | 保留官方 Tailscale。TailBridge 每会话一个接收实例，消息驱动，按需执行传输与绘制 |
| 网络核心与绕行 | 上游 Go tailscaled、系统 TUN、Linux 策略路由、现有 netmon 与 Taildrop | 一份 Go 运行时。把绕行编成同一二进制中的包，普通数据包不经过独立代理。Windows 继续使用官方服务 |

**进程预算**按功能拆分。Android 在隧道在线、APK 已退到后台、无传输且剪贴板空闲时，目标为模块管理的两个进程，即原生父进程和 tailscaled。手动停机后只保留一个阻塞等待开关的父进程。Windows 目标为一个额外驻留进程、两个长期自建线程。以上不含系统、Root 管理器、官方 Windows 服务、系统线程池和系统自行缓存的 APK 进程。实测仍须统计整组进程和所有线程。

一个进程无法在自身崩溃后执行恢复。只有在所有支持的 Root 管理器都提供并验证了独立监督能力时，才考虑省掉父进程。若按需启动 ART 使第一条消息明显变慢或破坏锁屏行为，则保留一个精简的热桥接进程，重新公布三进程预算。

### 目标进程关系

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

当前 Android 典型在线组合为 keepalive.sh、inotifyd、tailscaled、tailbridge-clip 四个常驻进程，收件循环与监督已合并。APK、su、独立命令和临时传输进程另计。目标架构把前两个进程合并，把最后一个改为按需运行。仅计完整功能下的空闲开销，不能用关闭剪贴板或关闭隧道后的数据替代。

## 基线证据

### 发布体积

本地 `dist` 的 v1.0.0 四件产物均匹配同目录 SHA256SUMS。完整包中的 APK、守护进程和模块 scripts 分别与本地 APK、种子二进制、工作树脚本逐字节相同。未做可复现构建证明。下表单位为字节。

| 项目 | 文件大小或条目原长 | ZIP 内压缩数据 |
| --- | ---: | ---: |
| APK | 274,584 | 233,822 |
| Windows EXE | 395,264 | — |
| 精简模块 / 完整模块 | 1,592,817 / 12,206,812 | — |
| tailscaled-arm64 | 28,901,670 | 10,328,795 |
| ts-bypass-arm64 | 3,211,424 | 1,294,607 |
| jq-arm64 | 921,504 | 284,944 |
| bridge.dex | 29,120 | 14,986 |

核心约占完整 ZIP 的 **84.6%**，独立绕行程序约占精简 ZIP 的 **81.3%**。合并绕行后仍会保留其业务代码。只有安装器、更新清单解析和维护命令都不再需要 jq，才能从包中移除它。文件大小不能推导 PSS、常驻堆或启动延迟。种子二进制的 Go 构建信息为 Go 1.27.4、`tailscale.com v1.106.6+dirty`、Android ARM64、CGO 关闭。上游版本由构建时选择。

### Windows 状态查询实测

本机 PowerShell 7.7、Tailscale 1.104.7，使用同一个已运行的官方服务。两条路径各预热一次，每轮各读一次，奇偶轮交换顺序。每组各 30 次，最近秩取第 15 和 29 个样本。计时包含启动 CLI 或新建管道、读完响应、解析 JSON 和检查 BackendState、Self.ID。没有复用连接，没有发送剪贴板或文件。

| 只读方式 | 第一组 P50 / P95 | 第二组 P50 / P95 |
| --- | ---: | ---: |
| `tailscale.exe status --json` | 42.26 / 63.30 ms | 39.48 / 44.41 ms |
| 受保护命名管道 GET `/localapi/v0/status` | 1.39 / 5.38 ms | 1.01 / 2.30 ms |

两次的中位差均超过 38 ms。优先替换 [transport.cpp](../desktop/windows/Native/transport.cpp) 的 `status()`。这项微基准包含两种接口自身的 JSON 格式差异，仅验证了状态读取路径。C++ 解析、冷启动、大型网络、能耗和最终投递延迟需分别测量。

### 空闲工作从哪里来

| 路径 | 源码行为 | 影响 |
| --- | --- | --- |
| [托盘拖放](../desktop/windows/Native/tray.cpp) | 已注册拖放事件，仍用 60 ms 超时检查鼠标，按下后 16 ms。启动时主动做一次 UI Automation 查找 | 无输入时理论约 16.7 次超时机会/秒。消息到达和系统调度会改变实数 |
| [APK 状态](../android/app/src/main/java/com/paras/tailbridge/StatusMonitor.java) | 前台网络回调与手动刷新合并，完成后再等 15 秒，暂停时退订 | 运行中的[单次状态查询](../android/module/tailscale/scripts/tailscaled.api)会查询版本、status、debug prefs，运行 jq、ip 等。原始 JSON 去重发生在这些工作之后 |
| [模块监督](../android/module/tailscale/scripts/keepalive.sh) | 与收件共用循环，每 30 秒检查，运行时执行 ip 和 awk，默认每 3 轮做完整健康探测，非空绕行配置每轮同步 | 清醒稳定一小时按间隔估算约 120 轮、40 次健康探测，配置绕行时另有约 120 次同步 |
| [收件](../android/module/tailscale/scripts/tailscaled.receive) | 已用 inotifyd 和 FIFO，启动及默认每 45 秒仍会请求 file get，FIFO 不可用时每 2 秒尝试 | 理论约 80 次定期拉取/小时。循环对停机和禁用也没有统一的拉取门控 |
| [剪贴板](../android/app/src/module/java/com/paras/tailbridge/ClipService.java) | 有隧道地址时常驻 ART 服务。APK 的 enqueue 和每次 status 又经 [app_process 客户端](../android/module/tailscale/scripts/tailscaled.clipboard)，单次结果等待最长 6 秒 | 普通发送即涉及多次进程启动。两端接收文本均会做两次身份核验，当前核验需要启动 CLI |

这是按代码周期计算的工作量。循环执行耗时、事件合并和休眠都会改变频率。普通超时不能直接折算为设备从深睡中唤醒的次数，更无法据此推算耗电百分比。

## 先解决的正确性问题

1. **TCP DNS 有明确的协议错误。** [移植补丁](../tools/daemon/patches/android-core.patch) 的 `handleLocalPackets` 在 CorpDNS 开启且外部 53 端口流量进入该分支时，同时截获 TCP 和 UDP。无载荷的握手包也被丢弃，有载荷时按单包查询，两种返回头都是 UDP。另一路 iptables DNAT 仅匹配 UDP。应让 TCP 经过完整的连接处理，复用[上游 TCP DNS 处理器](https://github.com/tailscale/tailscale/blob/v1.106.6/wgengine/netstack/netstack.go)，按 [RFC 7766 第 8 节](https://www.rfc-editor.org/rfc/rfc7766.html#section-8)处理长度字段、分段和连续请求。先验证流量确实被导向该处理器，再移除旧分支。UDP 对每个查询复制并开 goroutine 的路径应限制并发、积压和超时。补齐 IPv4 / IPv6、热点、VPN 共存、UDP 截断转 TCP、DNS 开关与绕行测试。
2. **大文件和剪贴板存在跨层超时冲突。** [Api.send](../android/app/src/main/java/com/paras/tailbridge/Api.java) 固定 600 秒，[模块](../android/module/tailscale/scripts/tailscaled.api)按大小最多给 14,400 秒。[Windows 文本](../desktop/windows/Native/receiver.cpp)期限 12 秒，内嵌的状态查询单次可等 30 秒。统一传递剩余时间，区分排队、无进度、用户取消和最终结果未知。长任务由服务持有，界面可重连查询。已提交但结果未知的发送禁止自动重试。
3. **Root 进程和更新需要同一套归属判断。** [service](../android/module/tailscale/scripts/tailscaled.service) 的 `owned_pid` 校验可执行文件路径，更新会重命名替换原路径。[更新器](../android/module/tailscale/scripts/tailscaled.update)还要完成刷新与回滚。用父子关系跟踪旧实例，测试“替换时旧进程仍活着”及“用户同时停机”。[启动脚本](../android/module/tailscale/scripts/start.sh)调用普通 start，会把 wanted 写成 running。迁移前要分别固定本次开机手动停机、重启设备后的产品语义，避免无意改变开机策略。
4. **身份缺失应拒绝操作。** 移植补丁的 `androidLookup` 在查询用户失败时回落到 root，`setGroups` 也可能只记录错误后返回成功。应让身份解析和降权失败显式中止，测试已授权账号及失败场景。此处是源码分支审查，未验证实际 SSH 会话可到达这些分支。剪贴板同样必须在最终写入前复核真实来源、当前账号、节点、平台、标签、接口与锁屏策略。

## Android APK

**选择 Java 与平台 View。** 当前最低 API 26、默认 target 34，已有动态配色、深浅主题、矢量图标、手势、浮动导航、自绘组件和系统文件选择器。Kotlin 加平台 View 也能实现相同体验，但没有可确认的运行时优势。Compose、Flutter、WebView 各自增加依赖、渲染或进程管理工作。全原生 C++ 绘制仍需对接 Activity、输入法、文件授权和无障碍。以上选项都无法解决当前最昂贵的 Root 调用链。

- **首帧和交互分开。** [MainActivity](../android/app/src/main/java/com/paras/tailbridge/MainActivity.java) 的 `addSharedText` 在界面线程写文件，稍后又由 [Stage](../android/app/src/main/java/com/paras/tailbridge/Stage.java) 复制。让文本作为有界待发送数据进入任务，保持“分享为文件”和“写剪贴板”的语义区别。首帧显示可用操作与加载状态，授权、缓存维护、文件元数据和状态读取放到后台。启动时不等待更新源。
- **把页面刷新缩小到变化行。** 目前 `render` 将全部页面置脏，`buildSend` 清空容器并创建所有节点行，空闲时还预建其他页。保留手势期间的页面缓存。按账号和稳定节点 ID 保存选择与视图状态，按变化字段局部更新。设备列表采用一个平台 ListView 和可复用行，内容区作为独立区域或列表页脚，避免在 ScrollView 内全量测量。绕行编辑继续使用独立草稿及版本冲突检查。大字体、焦点、键盘、滚动位置及选中文本必须跨刷新保留。
- **压缩状态链。** [Root.java](../android/app/src/main/java/com/paras/tailbridge/Root.java) 有三条按需打开的 shell 会话，命令各自创建超时线程，通用会话还会被下载或传输占用。改为前台通过一次 su 授权启动限权客户端，使用带请求 ID、版本和长度上限的本地会话。控制、绕行、文本和传输独立排队，批量字节走独立流。状态只保留最新一份，停止观察即退订，空闲关闭会话。旧模块仍按原命令调用。只读失败可以重连，写操作以任务 ID 查结果，避免当前通用异常重试重放写入。
- **减少大文件 I/O。** 现状是先暂存所有 URI，再按每个目标查状态，逐文件调用 CLI。优先用 ContentResolver 打开只读描述符，经双向鉴权且 SELinux 允许的 Unix 套接字传递，见 [LocalSocket](https://developer.android.com/reference/android/net/LocalSocket#setFileDescriptorsForSend(java.io.FileDescriptor[]))。su 标准管道无法直接传描述符，可用有背压的分块流。不可重复读取、多目标需固定快照、长度未知且下游要求明确长度、授权可能失效时才暂存一次。原子创建私有文件，按任务管理生命周期，避免按文件年龄误判仍在发送的缓存。只有模块已接管完整输入后，才向用户承诺界面退出仍可传输。
- **采用 iOS 风格的分组列表。** 使用 32sp 页面标题、13sp 分组标题、16sp 设置行、中性底色、圆角卡片和彩色图标。保留壁纸取色选项和纯黑模式。系统 sans-serif 与中文回退字体取代五套 Outfit 字重，原版字体压缩数据合计 94,180 字节。检查中英文混排、标题宽度、数字、深色主题和大字号。发布构建再对比 D8 和 R8，保留 Manifest、XML 自定义 View 和反射入口，APK 与模块 DEX 分开验证。

## Root 模块

### 进程和事件归属

| 事件 | 执行者 | 恢复与约束 |
| --- | --- | --- |
| 开机、用户启停、模块禁用、升级 | 原生父进程 | 接收控制请求、监听配置目录和子进程退出。串行提交生命周期变更，停机意图优先于恢复 |
| 地址、接口索引、默认路由、规则变化 | tailscaled 内部的 Android 适配代码 | 复用 netmon，补充缺失事件，合并突发变更，重新核对实际路由。隧道失效立即停止剪贴板收发 |
| 节点、偏好、健康状态变化 | tailscaled 生成精简快照 | 有前台订阅者才生成 UI 明细。重连、错序或状态缺失时重新取快照 |
| Taildrop 完成、存储重新可写 | Go 收件逻辑 | 串行导出并核实成功，失败保留原件，磁盘 I/O 不阻塞控制或转发 |
| 文本到达与锁屏刷新 | Go 网络端与按需 Java 桥 | 网络侧验证对端，系统侧检查主用户和解锁条件。正文只驻留于有界内存 |

父进程选 C++20 以便直接使用 Bionic 的系统调用和 RAII 管理描述符，静态链接最小必需的 C++ 支持库。C 同样可实现，但需要手动覆盖所有失败路径的资源释放。Rust 无需 GC，适合扩大到复杂的外部输入解析时重新比较。这里把网络、JSON 和策略计算留给已有 Go 运行时，父进程只接受固定操作和有限长度消息，无需再带一套异步框架。只允许通过 Root 授权的客户端，校验本地对端凭据。禁止开放通用 shell、任意文件读写或直接向普通应用暴露 LocalAPI。

1. **启动和退出。** 引导脚本在后台分支中 exec 父进程，避免阻塞模块管理器。由父进程创建子进程，使用 SIGCHLD、signalfd 和 waitpid 回收，子进程执行前恢复信号掩码，管理描述符设为 close-on-exec。启动前检查必要的服务与路径，启动后分别报告进程已起、LocalAPI 就绪、登录状态、隧道可用。取代开机额外等 5 秒、启动等 3 秒、API 再等 2 秒等固定等待。离线和待登录不触发崩溃恢复。父进程自身失效时，保留下一次授权操作的恢复入口，用实例锁、进程启动时间及已认证的控制连接识别存活实例，避免启动第二份隧道。
2. **故障与更新。** 正常路径阻塞等待。独立的低频、非唤醒式健康检查用于发现活着但卡死的进程，故障时限次复核、退避、冷却。保留 [release.sh](../android/module/tailscale/scripts/release.sh) 校验、6 小时发布缓冲、升级互斥、快照、版本验证和失败回滚。模块更新与补丁里的 `tailscale update` 应进入同一个受控流程。替换 [MainActivity](../android/app/src/main/java/com/paras/tailbridge/MainActivity.java) 中按实例计时的一小时在线检查，页面展示模块缓存，手动检查可即时触发。自动更新按持久化截止时间调度，避免按监督轮数计时。
3. **收件。** 对直接投递目录使用完成事件和启动补扫，对私有队列优先使用进程内 Taildrop 完成回调，独立客户端可用 [AwaitWaitingFiles](https://github.com/tailscale/tailscale/blob/v1.106.6/client/local/local.go) 长等待。上游已标记旧 [FilesWaiting](https://github.com/tailscale/tailscale/blob/v1.106.6/ipn/backend.go) 通知弃用。覆盖目录晚挂载、空目录被替换、事件溢出与断线重连。仅当监听确实不可用时退避补扫。保持静默、重名改名、跳过未完成文件、跨卷复制成功再确认和既有同名去重语义。停机时停止空拉取，保留已接收文件。
4. **剪贴板。** 将 TCP 43821 绑定及 HTTP 处理放到 Go，继续绑定 tailscale0 和本机隧道 IPv4。替换 [ClipSubmit](../android/app/src/main/java/com/paras/tailbridge/ClipSubmit.java) 的 Base64、临时 ART 客户端和反复查结果，改为一次提交、完成通知、必要时按 ID 重连。保持容量限制、队内有序、去重、超时不自动重发。入站连接并发受限，慢连接不能阻塞重新绑定。系统写入保持串行。
5. **锁屏兼容。** 首次解锁前拒绝收发，之后锁屏可写，最多保留最新一条 120 秒并复核原标记，最多刷新一次。优先用可用的解锁通知，不可靠时保留 [ClipRefresh](../android/app/src/module/java/com/paras/tailbridge/ClipRefresh.java) 的限时退避。只有待处理文本存在时才等待。保留 [SystemClipboard](../android/app/src/module/java/com/paras/tailbridge/SystemClipboard.java) 的签名探测并隔离失败。[Android 非 SDK 接口](https://developer.android.com/guide/app-compatibility/restrictions-non-sdk-interfaces)可能变化，不能假设 Root 上下文跨 ROM 一致。禁止将固定 Binder 事务号写入 C++。首条消息冷启动、快速连发、切用户和休眠恢复实测合格后再撤掉常驻桥。

## Windows 客户端

保留 [C++20 静态构建](../desktop/windows/Native/CMakeLists.txt)、Windows 10 1703 以上 x64 和 Windows 11 支持。现有原生 UI 已能提供高 DPI、深浅色、字体和矢量绘制。Rust 加 Win32 绑定也能实现，但更换语言不会消除当前等待、CLI 和位图副本。WinUI、WPF、WebView2 的额外部署或运行时需求在这个小型设置窗口里没有明确收益。

1. **先处理托盘。** [tray.cpp](../desktop/windows/Native/tray.cpp) 的常规等待改为 [MsgWaitForMultipleObjectsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjectsex) 无限等待。拖放开始后才短时跟踪，结束、取消、锁屏立即收起。首次靠近托盘才创建 UI Automation，投放时重新核实图标位置。微软说明[拖放开始与结束事件由应用发送](https://learn.microsoft.com/en-us/windows/win32/winauto/event-constants)，仅设置无限等待可能漏掉部分来源。用资源管理器、浏览器选文和压缩软件验证。缺事件时对比[Raw Input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-raw-input) 鼠标按键提示与原路径，同时测高回报率鼠标移动成本和远程桌面。兼容性未达标时保留原检测作为回退。
2. **线程按任务分配。** [receive()](../desktop/windows/Native/app.cpp) 当前为主线程加文本、文件、拖放、接收四个工作线程。目标为主消息线程负责热键、WTS、地址通知和非阻塞 accept，独立 STA 负责 OLE 拖放，隔离 UI Automation 卡顿。已连接套接字交给限量异步操作，主线程不做阻塞读写。发送维持两条逻辑 FIFO，各自从空变为非空才调度一个执行者，排空后释放，保证文本不会排在 ZIP 后面。COM 对象遵循所属 apartment，跨线程传递已捕获数据。设置窗口按需创建，独立启动时优先激活现有实例。
3. **降低状态请求成本。** 先只替换只读查询，按[官方管道路径](https://github.com/tailscale/tailscale/blob/v1.104.7/paths/paths.go)与[身份识别级别](https://github.com/tailscale/tailscale/blob/v1.104.7/safesocket/pipe_windows.go)连接。复用 [status.cpp](../desktop/windows/Native/status.cpp) 的整数身份处理，限定响应长度、分块、取消与总时限。服务不可用或版本不兼容时回退官方 CLI，身份不明时拒绝写入。[LocalAPI 客户端](https://github.com/tailscale/tailscale/blob/v1.104.7/client/local/local.go)明确提示接口稳定性有限，禁止把缓存列表当作最终授权。文件发送先保留 CLI，直连经按版本测试后再启用。已开始发送的请求不能跨后端重放。
4. **缩小峰值内存。** [队列](../desktop/windows/Native/queue.hpp)各限 32 项和 128 MiB，尚未计入已出队任务、编码缓存及 ZIP 目录。[WIC](../desktop/windows/Native/clipboard.cpp) 对 PNG 也解码重编码，32 Mi 像素的 BGRA 表示约 128 MiB，输出 HGLOBAL 还会复制到字符串。把在途数据纳入预算，优先共用一份编码结果，超限产生明确反馈。保留重编码对异常输入和元数据的处理语义。[ZIP](../desktop/windows/Native/archive.cpp) 已用两个 64 KiB 缓冲和 ZIP64 流式写入，但预存所有路径。改为逐文件夹构建批次，仅保留中央目录必要信息，超大目录按需暂存索引。
5. **保持视觉与操作反馈。** [ui.cpp](../desktop/windows/Native/ui.cpp) 的 40 ms 计时器只在查询期间运行，改为完成消息和请求代次校验，关窗后丢弃旧结果。保留现有 DirectWrite 字体缓存、DPI 重排、选中态与危险操作色，增加高对比度、键盘焦点与无障碍名称验证。热键仍直发默认设备，按钮保留预览，锁屏拒绝。可选 [PowerShell 方案](../desktop/windows/scripts/README.md)维持独立入口，右键发送与自定义收件目录要有等价路径，默认不额外开启 PowerShell 和 file get --loop。

## 网络核心与绕行

### 为什么继续选择 Go

[构建脚本](../tools/daemon/build-binaries.sh)从指定上游标签取源码，应用[平台转换](../tools/daemon/port-android.sh)和[核心补丁](../tools/daemon/patches/android-core.patch)，已经使用 featuretags、单一 CLI / daemon 二进制、裁剪符号和 CGO 关闭。仓库没有完整上游源码。本次对照了种子版本的相关接口和处理分支，未对所有上游依赖做逐行审计。

| 方案 | 运行时收益与代价 | 决策 |
| --- | --- | --- |
| 上游 Go 核心，平台逻辑编入同一进程 | 复用已有网络监控、连接状态、加密隧道、NAT 穿透、DERP、ACL、DNS、Taildrop、SSH 与退出节点。仍有 GC 和运行时线程 | 默认选择。性能比较覆盖整机进程组 |
| C++ / Rust 自研完整核心 | 有机会降低常驻堆与 GC 尾延迟，语言本身无法保证同等功能、功耗、漫游和互操作 | 只有在相同功能矩阵、跨版本回归和整机实测均胜出时改选 |
| 内核 WireGuard 配合用户态控制面 | 部分设备的转发 CPU 有下降空间，内核能力、路由、数据包策略与中继路径需逐项验证 | 仅作为能力探测后的实验路径。禁止为了直连吞吐牺牲中继、策略和旧内核兼容 |
| APK 嵌入第二个网络核心，或 Windows 再开一个节点 | 重复身份、网络连接、堆、线程与状态同步 | 排除 |

**数据路径。** 继续使用系统 TUN 和策略路由，优先直连，保留中继和用户态降级路径。降级模式必须明确标示能力，缺少可绑定接口时关闭对应剪贴板和绕行，避免健康检查将降级误判为无限重启。不要让新建的控制、展示或剪贴板逻辑逐包执行。检查补丁固定 MSS 1200 在热点、低 MTU、双 VPN 和正常链路上的重传率及吞吐，只有路径验证充分才缩小匹配范围。UDP 批处理、缓冲池与 Go GC 参数在采样确认瓶颈后再调，避免常驻大缓冲、强制单线程或过低内存限制带来的 CPU 和尾延迟回升。参考 [Go GC 指南](https://go.dev/doc/gc-guide)。

**状态路径。** 已启用上游 [Linux netmon](https://github.com/tailscale/tailscale/blob/v1.106.6/net/netmon/netmon_linux.go)，先复用其路由和地址事件，检查具体机型会否退化为轮询。对接 [IPN 通知](https://github.com/tailscale/tailscale/blob/v1.106.6/ipn/backend.go)时使用当前版本支持的初始状态和节点变更，保留偏好、健康及登录变化，避免假定所有链路字段都会推送。仅在相关页面可见且事件缺失时，按需刷新直连、中继与活动状态。避免同时订阅内部事件和完整外部事件流。更新前验证模块、APK、daemon 能力握手，旧版本拒绝未知命令并保留原有路径。

**绕行路径。** [配置解析](../android/bypass/config.go)、[选表](../android/bypass/network_linux.go)、[规则核验](../android/bypass/rules_linux.go)、[防火墙例外](../android/bypass/firewall_linux.go)和[事务恢复](../android/bypass/main_linux.go)组成一个 Go 包。由一个执行者在配置、上游重建 ts-input、地址、接口、路由或 netd 表映射变化时计算差异。每轮按接口缓存查询结果，避免每个端口重复枚举。规则变动后仍逐条核验内核是否接受端口选择器。只管理自身标记规则，保留优先级 12400、协议标记 242、lo 限定、Quad100 保留端口及精确回包例外。使用系统 iptables 兼容不同设备，仅在变更、发现漂移或必要的低频核查时启动它。

外部防火墙重建未必产生可见路由事件。保留合并后的低频核查，处理 [Netlink 消息丢失](https://man7.org/linux/man-pages/man7/netlink.7.html)和 [inotify 队列溢出](https://man7.org/linux/man-pages/man7/inotify.7.html)，通过重读实际状态恢复。忽略自身写入引发的重复通知，保证再次执行不会重复追加。配置清空、接口复用、停机和异常退出必须撤销失效规则。服务停止时通过同一二进制的短命子命令提供查看、编辑与故障清理，沿用锁和旧配置比对，避免常驻第二个 Go 程序。

### 传输兼容契约

保留[既有协议](DEVELOPMENT.md#剪贴板直传)。文本限 256 KiB UTF-8，固定 HTTP PUT 和 100 Continue，Windows 返回 204，Android 返回 202。Windows 锁屏拒绝写入。文件、图片、目录继续走 Taildrop，保持多设备选择、重名处理和文件夹 ZIP64。Android 文件发送优先采用上游 [PushFile](https://github.com/tailscale/tailscale/blob/v1.106.6/client/local/local.go) 所需的稳定节点 ID，避免按旧 IP 长时间发送。对接前验证文件授权、大小、失败回执和传输中断的实际行为。保留文件与文本各自的目标筛选规则。

## 落地次序与验收

按收益与回归风险排序。每步独立测量，保留上一条可工作的路径，避免两套监听器同时消费同一条消息或同一文件。

| 顺序 | 交付内容 | 通过条件 |
| --- | --- | --- |
| 1 | DNS、超时、身份与更新的回归用例及修复 | TCP / UDP DNS 均可用，升级失败能回退，拒绝未授权写入，断开时不重复投递 |
| 2 | Windows 管道读状态，托盘改事件等待，按需工作线程 | 常规静止场景没有周期性鼠标检查，热键和拖放覆盖面不降。重新测实际 C++ 收发 P95 |
| 3 | Android 前台状态订阅、增量 UI、统一结果通知 | 稳态前台无 15 秒 CLI 刷新，后台无 APK 轮询。慢传输和更新不阻塞绕行、停止和剪贴板 |
| 4 | 原生父进程接管监督，Go 合并绕行、收件与监听 | 正常在线无周期性 status、file get、ip 或 ts-bypass 子进程。设备断网和故障后可恢复，手动停机不被拉起 |
| 5 | 按需 ART、文件描述符传输、字体与构建裁剪 | 验证首条文本 P95、峰值内存、能耗、视觉与兼容性。仅保留指标改善且不破坏功能的修改 |

### 可复测的比较方法

- **空闲。** 同一设备、系统、账号规模、网络和电量区间，交替跑基线与候选版。建议预热 5 分钟，每轮静置 30 分钟，至少 3 轮，另测数小时熄屏。分别测关闭、在线无流量、启用绕行、断网和网络切换。Windows 加测仅运行官方服务和鼠标持续移动。记录 CPU 毫秒/小时、上下文切换、定时器、实际唤醒、网络与磁盘字节、派生进程数、线程峰值和能量。探针本身不能高频唤醒设备。
- **资源。** Android 用 Perfetto、dumpsys meminfo、smaps_rollup 和[功耗分析](https://developer.android.com/topic/performance/power/setup-battery-historian)或外接功率计，汇总父进程、daemon、APK、ART、su 和短命子进程。Windows 用 [WPR / WPA](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/windows-performance-recorder) 记录 CPU、调度、进程和 I/O，分开统计 Private Bytes 与私有工作集。分别报告启动、稳态、峰值和传输后回落，避免相加共享 RSS。
- **速度与界面。** 冷、热启动各至少 30 次，分报 P50 / P95。Android 按 [TTID 和 TTFD](https://developer.android.com/topic/performance/issues/launch-time)区分首帧与可操作时间，另测首次 Root 授权及隧道上线。测 5 / 50 / 500 节点时的滚动、手势、内存和掉帧。Windows 测启动到热键可用、打开设置到列表可选、托盘定位、首条文本与连续发送。界面覆盖中英文、深浅色、系统字体缩放、键盘和读屏。
- **传输与故障。** 直连、DERP 分开测，记录有效吞吐、CPU 时间/GiB、能量/GiB、文本 P95 和大文件并发下的响应。覆盖 1 B 与 256 KiB 文本、图片、大批小文件、超过 4 GiB 的目录、空间不足、重名、重启、切账号、首次解锁、锁屏、手动停止、路由漂移、网卡同 IP 换索引、更新中断和回滚。Android 至少覆盖 API 26 与当前支持的新系统、Magisk 和 KernelSU，Windows 覆盖 10 与 11、不同 DPI 及 Explorer 重启。

先要求兼容和稳定性用例通过。比较性能时，若差异落在重复测量波动内，保留更简单的方案。若省内存却增加空闲耗电，或压缩进程数却恶化首条消息响应，保留独立的测量结果和回退选择。

### 本次验证范围

已运行 `sh tests/android.sh`、`sh tests/module.sh`、`./tests/clipboard/test.ps1` 与 Windows 主机的 `go -C android/bypass test -count=1 ./...`。通过 JVM、模块模拟、Windows 原生与 Java 回环互操作、ZIP、WIC、Direct2D 预览和 Go 配置测试。Windows 预览生成 24 种组合，抽查中文深色设置、中文浅色设备选择和英文浅色设置。没有实机运行 Android 或测试真实跨设备投递。主机缺少 jq，未运行 `tests/android-network.sh`。Windows Go 测试不包含 Linux 专属逻辑或 Android 网络命名空间测试。尚无整机内存、功耗、真实启动和吞吐的对照数据。
