# TailNova 桌面客户端

Windows 与 Linux 共用三个页签：**设置**集中账号、默认发送设备、接收目录、启动、版本和快捷键；**网络**提供出口节点、子网路由、绕行规则、DNS 和地址等设置；**共享**可管理本机共享及复制 WebDAV 地址。切换页签不会另开 TailNova 管理窗口。选择本机文件夹时仍使用系统选择器。

Windows 和 Linux 客户端都能与同一 Tailscale 账号下的 Windows、Linux、Android 设备互传剪贴板和文件。安装包自带网络核心和命令行工具，无需另装官方 Tailscale 客户端。

在 **设置 → 连接内核** 可以切到官方 Tailscale 或 TailNova 的自带内核。先结束正在进行的传输，确认目标后按系统提示授权；当前内核不可用时，也可以直接选择目标。切换会短暂断网，切换过程中不使用旧账号、设备或网络设置。目标内核的本地 API 就绪后才显示成功；若启动失败，会尝试恢复原服务及其连接状态，并单独提示恢复结果。不迁移账号。两端切换均持久停用另一项网络服务，避免开机、客户端启动或服务故障恢复时发生冲突；Linux 使用 systemd mask 和原生有序互斥规则。目标服务必须已安装；首次使用自带内核可能需要单独登录。

## Windows 安装

按系统架构选择 `TailNova-<版本>-amd64.exe`（x64）或 `TailNova-<版本>-arm64.exe`（ARM64）。安装网络服务需要管理员权限。开始菜单和桌面快捷方式均按勾选创建。勾选开始菜单时，安装程序也会在 Windows 允许的情况下尝试固定。两项均未勾选时，可在安装完成页选择「打开」，或运行 `%ProgramFiles%\TailNova\TailNova.exe`。打开后可在「账号」一行登录。

Windows 一次只启用一套网络服务。安装时，如果官方服务已经启用，TailNova 保留官方服务的当前运行状态并禁用自带服务；如果官方服务未安装或已禁用且已停止，则选择自带内核。切换时先禁用并停止旧服务，等待守护进程退出，再启用和启动目标服务并检查其专用 LocalAPI。停止当前服务不会自动启动另一套内核；若两套服务都停止，可以在设置中明确选择并启动其中一套。官方客户端的重新安装或管理员手动更改服务配置时，自带内核会监测到官方服务重新启用并退出，不会在后台自动接管。

使用官方服务时，账号和核心更新由官方客户端管理，收件位置为 Windows 下载文件夹。使用自带内核时使用独立账号和收件目录。两个节点身份相互独立，不会为了挽救连接而自动改用另一个账号。Windows 托盘接收器使用当前选择内核的持续 IPN 事件订阅维持登录用户的会话，与官方 GUI 的工作方式一致；切换时关闭旧订阅，不需要为保持连接新增后台进程。

升级可直接运行新安装包，不用先退出。安装器和卸载器会关闭本次登录会话中这份 TailNova 的设置窗口和托盘，并清理无窗口的客户端残留；不会按名称结束其他安装或官方 Tailscale。正在手动执行的传输、CLI 或核心更新请先等它完成。卸载可从 Windows 的「已安装的应用」进行；卸载会清理 TailNova 的服务和当前用户的应用设置，但保留收件文件和节点身份。如需退出本设备的账号，请先运行 `tailnova logout`。

切换到自带内核前会记住官方服务原有的自动或手动启动模式，切回官方或卸载 TailNova 时恢复该模式，不擅自启动已停止的官方服务。请通过 TailNova 的内核选择切换，不要同时手动启用两个服务。


## Linux 安装

适用于使用 systemd 249 或更高版本、支持 TUN 的 64 位 Linux 图形桌面。桌面程序需要 GTK 4.10+、libadwaita 1.4+ 和 GLib/GIO；剪贴板需要 Wayland 或 X11 会话，不能在纯 SSH 终端中使用。

在 Debian / Ubuntu 的安装包所在目录安装。下面以 1.0.0 为例，实际版本以下载的文件名为准：

```sh
dpkg --print-architecture    # amd64 或 arm64
sudo apt install "./TailNova-1.0.0-$(dpkg --print-architecture).deb"
```

从系统应用菜单打开 **TailNova**，在「账号」一行登录自带内核（使用官方服务时请从官方客户端登录）；也可在自带内核模式运行 `sudo tailnova up` 并打开输出的授权链接。若当前用户没有管理节点或使用 Taildrop 的权限，由管理员为当前后端配置操作员（自带内核用 `sudo tailnova set --operator="$USER"`；官方服务用 `sudo tailscale set --operator="$USER"`）。不要用 `sudo` 启动图形界面。

Linux 同样一次只启用一套网络服务。安装时如官方服务已启用且自带服务未运行，保留官方服务原有运行状态；如已运行自带内核且官方已停止，升级保留自带选择。两套服务通过 systemd 持久 mask 互斥，切换时先阻止旧服务启动、等待进程和路由清理彻底完成，再启用目标并检查其 LocalAPI。停止当前服务不会自动拉起另一服务；两套服务都停止时请在设置中明确选择目标。使用自带内核时，`tailnova0` 网卡、`/var/lib/tailnova-core` 状态和私有 LocalAPI 均独立于官方服务。切回官方或卸载 TailNova 时恢复被 TailNova 暂时屏蔽的官方服务原有启动模式，不擅自启动已停止的官方服务。升级时用同一条 `apt install` 命令指定新包；卸载用 `sudo apt remove tailnova`。

桌面主窗口包含「设置」「网络」「共享」三页。「默认发送设备」和「接收文件夹」都在「设置」中；要查看可选发送设备，打开设备选择器即可。

## 网络设置

Windows 和 Linux 均可在「网络」页选择出口节点或不使用出口节点、允许出口节点局域网访问、接受 Tailscale DNS、发布子网路由、将本机设为出口节点、接受子网路由、阻止入站连接，并打开管理控制台和 DNS 控制台、复制本机 IPv4/IPv6 地址。配置读取和修改始终针对当前正在运行的内核。Linux 当前用户无管理权限时，会通过系统授权修改设置；不用以 root 启动图形界面。

发布子网路由时输入以逗号分隔的 IPv4/IPv6 CIDR 网段，留空停止发布子网。出口节点发布开关与子网路由独立，公布的路由需管理员批准或符合自动批准策略才可使用。本机不能同时作为出口节点并使用其他出口节点。

## Taildrive 共享文件夹

**共享一个文件夹（Windows、Linux）**：打开主窗口的「共享」页。Windows 和 Linux 都在「我共享的」下点「添加文件夹」。已有共享旁的「⋯」菜单可重命名或停止共享。选择本机目录，为它起一个共享名，核对路径后再发布。只有手动选择的目录会发布；停止共享不会删除文件。这不是同步，也不会共享下载目录。谁能看、谁能修改，由网络管理员设置；本机无法可靠列出所有获准的用户或判断他们的有效权限。

Windows 自带核心由当前登录用户的 TailNova 托盘按需提供实际文件服务。关闭主窗口或锁屏不影响共享；退出托盘、注销或断开该桌面会话会停止文件服务。请保留后台运行，需要登录后恢复共享可开启自启动。共享服务以普通用户权限访问目录，不以系统账户或提升后的管理员权限访问；使用官方核心时由官方客户端提供文件服务。

**别人共享给我的（三端）**：Windows 和 Linux 在「共享给我的」点「复制 WebDAV 地址」，安卓在「设置 → Taildrive」复制同一个地址 `http://100.100.100.100:8080/`。在自己选择的 WebDAV 客户端（例如安卓 Material Files）中打开。TailNova 不提供远程目录浏览、盘符映射或挂载。安卓不发布本机目录；推荐使用与 APK 匹配的完整模块。

**第一次未开通怎么办？** 不需要将管理 API 令牌交给 TailNova。共享页内的首次教程以默认 JSON 编辑器为例：在顶层添加设备能力，在已有 grants 数组中添加 Taildrive 读写授权。保留原有网络和 SSH 规则。同一网络的设备可读取、修改或删除主动共享目录里的文件；未分享的目录不会开放。点击单独列出的配置文件网址后，浏览器才会打开官方「访问控制」页面。应用不会弹出开通向导或替你修改网络规则。共享窗口跟随系统外观：浅色模式白底黑字，深色模式黑底白字。管理员可按 [Tailscale 官方指引](https://tailscale.com/docs/features/taildrive#configure-taildrive)在管理台启用所选共享电脑和访问设备，并为需要的共享指定只读或读写。管理员处理后回到应用，点刷新/重试。共享页只在确认两项共享权限均未开通时显示 JSON 教程；正在检查或暂时无法确认权限时显示相应提示，不会把未知状态当作未开通。

**如何分辨结果**：目录为空只说明当前没有可见项目。单个目录拒绝访问，请联系共享者；连接中断、服务未启动或状态未知时先恢复连接再重试。更换账号或后端后重新刷新。

**绕行规则**：在「网络 → 绕行规则」设置最多 16 个目的 IPv4 地址或规范 CIDR，多个用逗号分隔，留空清除。选用自带核心及出口节点后，允许的匹配流量由系统本地路由发送；未使用出口节点时仅保存规则。Tailnet、服务地址及已接收子网路由不允许被绕开，强制出口策略下不会启用。官方核心不支持此功能，PC 不提供端口、域名或程序级分流。自带核心的命令行等价操作是 `tailnova set --tailnova-bypass-routes=192.168.1.5/32`，用空值 `--tailnova-bypass-routes=` 清除；以当前用户实际网络为准。Android 在「网络 → 绕行规则」进入独立规则管理页，保留协议/端口和出口接口设置。

## 窗口大小

设置窗口可自由拉伸。宽屏时内容居中显示；窄窗口下，Windows 会把操作按钮放到说明下方，Linux 会把按钮收成图标（悬停可看说明）。窗口较矮时可纵向滚动，Linux 的设备选择窗口也可以单独调整大小。

## 发送与接收

1. 两端登录同一账号并保持在线。在文件管理器复制文件或文件夹，或在其他应用复制文字、图片。
2. 按 **Ctrl+Shift+Space**，或在托盘点「发送剪贴板」。如果「默认发送设备」是「每次询问」，只弹出设备列表，不打开设置；点选目标即发送，按 `Esc` 取消。临时选择不会改变默认设备。已指定默认设备时直接发送，不会自动改发到其他设备。
3. 发送时会独立显示轻量浮动进度通知，包含排队、当前文件、真实已发送字节、可确定的百分比及实时传输速度；流式 ZIP 等总量未知时不会伪造百分比，缺少有效字节样本时不会估算速度。点「取消」可撤销排队任务或中断正在进行的发送，已送达的项目不会被撤回。点「隐藏」不会取消任务，可从托盘「发送进度」重新查看后台任务（Windows 文件右键发送的独立通知可从任务栏恢复）。Windows 和支持 X11 的 Linux 桌面默认在工作区右下角浮动；Linux Wayland 下通知的位置和层级由桌面合成器管理。
4. 对方收到的文字会写入剪贴板；桌面锁屏期间照常接收文本，解锁后自动写入最新一条。图片以 PNG、文件夹以 ZIP 通过 Taildrop 发送，锁屏不影响自动收件。文件保存在系统下载目录的 `TailNova` 子目录（Windows 官方核心使用下载目录），重名自动改名；除 Windows 官方核心外，均可在「接收文件夹」更改。桌面直接通过当前核心的 LocalAPI 收发文件，无需驻留文件传输 CLI；文件夹按内容选择 ZIP 压缩或原样存储。**复制文件本身才会发送文件；复制路径只会发送文字。**

设置窗口按功能分组显示账号、传输、应用与网络配置；顶部全局「刷新」按钮（`F5`）在各页均可用，统一刷新连接状态、设备、网络设置及已打开的共享列表，不丢弃正在编辑的共享表单。关闭窗口会释放主窗口和状态订阅，但不会退出后台接收器；若要停止收发，从托盘选择「退出 TailNova」，会一起关闭设置窗口和托盘进程；系统网络服务独立运行。开启「开机自启动」后，后台接收器会在当前用户登录桌面时启动。

| 操作 | Windows | Linux |
| --- | --- | --- |
| 选择设备 | 在鼠标位置弹出设备菜单，分行显示名称和 IP 地址。可用方向键和 `Enter` 选择，`Esc` 取消 | 在独立小列表中单击，或用方向键和 `Enter` 选择；切到其他窗口即取消。Wayland 由桌面决定弹出位置，指定默认设备时也可能短暂出现剪贴板提示 |
| 更改快捷键 | 在「设置快捷键」录入组合键，`Enter` 保存，`Esc` 取消 | 通过桌面的 `GlobalShortcuts` 门户设置，首次注册可能需要确认；桌面不支持时可改用托盘或命令 |
| 直接发送文件 | 使用 `TailNova.exe --send-files` 指定文件 | 使用 `tailnova --send-files` 指定文件 |
| 用户设置 | `HKCU\Software\TailNova\Clipboard` | `~/.config/tailnova/config.ini`；自动启动项在 `~/.config/autostart/tailnova.desktop` |

## 命令行与更新

`tailnova status` 查看状态，`tailnova ip -4` 查看地址，`tailnova down` 断开而不注销。Linux 上管理网络状态可能需要 `sudo`。桌面程序的命令如下；Windows 示例在应用安装目录运行，区别于 PATH 上的网络 CLI。

| 操作 | Windows（PowerShell） | Linux |
| --- | --- | --- |
| 打开设置 | `.\TailNova.exe` | `tailnova gui` |
| 后台运行 | `.\TailNova.exe --background` | `tailnova --background` |
| 发送剪贴板 | `.\TailNova.exe --send-clipboard` | `tailnova --send-clipboard` |
| 发送指定文件 | `.\TailNova.exe --send-files "C:\Files\hello.txt"` | `tailnova --send-files ~/Documents/hello.txt` |
| 检查核心与本机网卡 | `.\TailNova.exe --check` | `tailnova --check` |
| 退出桌面程序 | `.\TailNova.exe --quit` | `tailnova --quit` |

「TailNova 版本」检查应用安装包；「Tailscale 内核」只检查网络核心。命令行用 `tailnova update --check` 检查核心；更新时在 Windows 管理员终端运行 `tailnova update`，Linux 运行 `sudo tailnova update`，无需重装桌面程序。中断后的恢复方法见[核心更新说明](../docs/CORE-UPDATES.md)。

## 常见问题

- **设备列表为空：** 在两端运行 `tailnova status`，确认同账号、在线、无标签。列表只显示符合条件的其他 Windows、Linux 或 Android 设备。
- **文本未收到：** 确认对方已运行 TailNova 并连接同一账号。文本在 Tailscale 隧道内通过 TCP 43821 直传，最大 256 KiB（UTF-8）；接收端会区分「已接收」和「已写入剪贴板」，桌面锁屏时暂存最新文本，解锁后写入。未确认不会自动重发，重试前先与对方核实。仅通过 Tailscale 访问策略和防火墙允许可信设备，不要把该端口转发到外部网络。
- **找不到收到的文件：** 先查看设置里的「接收文件夹」，再检查是否有其他程序同时从 Taildrop 收件箱取件。Linux 上托盘不可见时，GNOME 可使用 AppIndicator 扩展。

## 构建与测试

从仓库根目录运行对应平台的命令。每个桌面打包目标都会生成 **amd64 和 arm64 两份安装包**及 SHA-256 清单，输出到 `dist/`；被替换的旧产物在 `dist/_history/`。 如需降低编译期间的桌面负载，两端均可设置 `TAILNOVA_JOBS=2`，Go 构建可同时设置 `GOMAXPROCS=2`。

### Windows 构建

准备 PowerShell 7、Go、CMake 3.25+、Ninja、NSIS 和 MinGW-w64。ARM64 使用支持 AArch64 的 LLVM-MinGW，可用 `TAILNOVA_LLVM_MINGW` 指向解压目录。

```powershell
python tools/package.py windows
python tests/run.py desktop
# 仅安装器/注册表等隔离夹具：
pwsh -NoProfile -File tests/desktop/windows/test.ps1 -FixturesOnly
```

### Linux 构建

准备 Go、CMake 3.20+、Ninja、pkg-config、`dpkg-dev` 及 GTK4、libadwaita、zlib 开发包。双架构打包还需要另一架构的 GNU C++ 交叉编译器、开发包和 pkg-config 元数据；只开发本机程序可运行 `bash desktop/linux/build.sh`，不必准备另一套工具链。运行图形测试需要 Xvfb 和 D-Bus。

```sh
python3 tools/package.py linux
python3 tests/run.py desktop
```

[common/](common/) 放两端共享的设置定义、设备筛选和传输逻辑；[windows/](windows/) 和 [linux/](linux/) 分别实现 Win32/Direct2D 和 GTK4 桌面集成；[updater/](updater/) 是独立更新器。更多细节见[架构说明](../docs/ARCHITECTURE.md)、[打包依赖](../tools/README.md#本机依赖)和[测试指南](../docs/DEVELOPMENT.md#运行测试)。
