# TailNova 桌面客户端

Windows 与 Linux 共用四页侧边导航：**主页**管理设备开关、发送方式、接收目录和快捷键；**网络**提供出口节点、子网路由、绕行规则、DNS 和地址等设置；**共享**同页管理本机共享及复制 WebDAV 地址；**设置**集中账号、自启动和版本更新。切换页面不会另开 TailNova 管理窗口。选择本机文件夹时仍使用系统选择器。

Windows 和 Linux 客户端都能与同一 Tailscale 账号下的 Windows、Linux、Android 设备互传剪贴板和文件。安装包自带网络核心和命令行工具，无需另装官方 Tailscale 客户端。

桌面端只使用 TailNova 自带内核。安装器在后台处理冲突保护，正常安装界面不显示服务状态、冲突警告或命令。打开 TailNova 后，仅在官方 Tailscale 服务实际活动（运行、启动中或尚未停止等）时显示冲突警告；已经停止的官方服务不会因为配置为自动启动或已启用而触发告警。官方服务活动时 TailNova 拒绝启动或停止自己的网络服务，无论两者启动顺序如何。TailNova 不自动停启、接管、禁用、卸载或修改官方客户端的服务、配置及节点身份。若需重新使用 TailNova，请先自行停止官方服务，再启动 TailNova：Windows 在管理员 PowerShell 中依次执行 `Stop-Service -Name Tailscale` 和 `Start-Service -Name TailNovaCore`；Linux 在终端依次执行 `sudo systemctl stop tailscaled.service` 和 `sudo systemctl start tailnova-core.service`。主页在恢复提示中提供独立的「复制停止命令」和「复制启动命令」按钮，复制的只有对应命令，TailNova 不会执行。Windows 的冲突提示、网络规则编辑、应用提示和更新确认使用与主界面一致的原生自绘主题。官方服务停止后，TailNova 不会自动重新启动自身服务。网络互通、Taildrop、Taildrive 和官方管理控制台兼容性不变。

## Windows 安装

按系统架构选择 `TailNova-<版本>-amd64.exe`（x64）或 `TailNova-<版本>-arm64.exe`（ARM64）。安装需要管理员权限。安装向导在同一页展示版本、安装信息和快捷方式选择，点击「安装」后显示文件准备、安装及完成进度。安装失败及架构不匹配的诊断直接在安装向导内展示。开始菜单和桌面快捷方式均按勾选创建。勾选开始菜单时，安装程序也会在 Windows 允许的情况下尝试固定。两项均未勾选时，可在安装完成页选择「打开」，或运行 `%ProgramFiles%\TailNova\TailNova.exe`。打开后可在「账号」一行登录。

Windows 的 TailNovaCore 服务、LocalAPI、网卡与官方客户端独立。首次登录需使用 TailNova 自带内核的节点身份。

Windows 托盘接收器使用自带内核的持续 IPN 事件订阅维持登录用户的会话，无需为了保持连接新增后台进程。收件目录可在主页更改。

升级可直接运行新安装包，不用先退出。安装器和卸载器会关闭本次登录会话中这份 TailNova 的设置窗口和托盘，并清理无窗口的客户端残留；不会按名称结束其他安装或官方 Tailscale。正在手动执行的传输、CLI 或核心更新请先等它完成。卸载可从 Windows 的「已安装的应用」进行；卸载会清理 TailNova 的服务和当前用户的应用设置，但保留收件文件和节点身份。如需退出本设备的账号，请先运行 `tailnova logout`。


## Linux 安装

适用于使用 systemd 249 或更高版本、支持 TUN 的 64 位 Linux 图形桌面。桌面程序需要 GTK 4.10+、libadwaita 1.4+ 和 GLib/GIO；剪贴板需要 Wayland 或 X11 会话，不能在纯 SSH 终端中使用。

在 Debian / Ubuntu 的安装包所在目录安装。下面以 1.0.0 为例，实际版本以下载的文件名为准：

```sh
dpkg --print-architecture    # amd64 或 arm64
sudo apt install "./TailNova-1.0.0-$(dpkg --print-architecture).deb"
```

从系统应用菜单打开 **TailNova**，在「账号」一行登录自带内核；也可运行 `sudo tailnova up` 并打开输出的授权链接。若当前用户没有管理节点或使用 Taildrop 的权限，由管理员为自带内核配置操作员（`sudo tailnova set --operator="$USER"`）。不要用 `sudo` 启动图形界面。

Linux 使用独立的 `tailnova0` 网卡、`/var/lib/tailnova-core` 状态和专用 LocalAPI。安装期间后台执行官方服务冲突保护，不在正常 apt/dpkg 输出中显示服务状态或恢复命令；打开应用后才显示冲突警告。官方活动时 TailNova 自带服务保持或转为停止，用户可在手动停止官方服务后自行启动 TailNova。升级时用同一条 `apt install` 命令指定新包，运行中的服务不自动重启，请自行重启以加载新内核；卸载前若服务在运行，请自行停止，再运行 `sudo apt remove tailnova`。

主页显示连接、账号、本机地址和在线/离线设备，可通过开关勾选多台接收设备，勾选状态自动保存。设备列表上方的发送方式可切换为「每次选择」或「按勾选」。主页提供发送剪贴板、发送进度、打开或更改接收目录、设置快捷键等操作。直接选择文件发送仍可使用托盘或命令行。

## 网络设置

Windows 和 Linux 均可在「网络」页选择出口节点或不使用出口节点、允许出口节点局域网访问、接受 Tailscale DNS、发布子网路由、将本机设为出口节点、接受子网路由、阻止入站连接，并打开管理控制台和 DNS 控制台、复制本机 IPv4/IPv6 地址。配置读取和修改始终针对当前正在运行的内核。Linux 当前用户无管理权限时，会通过系统授权修改设置；不用以 root 启动图形界面。

发布子网路由时输入以逗号分隔的 IPv4/IPv6 CIDR 网段，留空停止发布子网。出口节点发布开关与子网路由独立，公布的路由需管理员批准或符合自动批准策略才可使用。本机不能同时作为出口节点并使用其他出口节点。

## Taildrive 共享文件夹

**共享一个文件夹（Windows、Linux）**：打开主窗口的「共享」页。Windows 和 Linux 都在同一个共享板块点「添加文件夹」。每个共享文件夹行可直接「重命名」或「停止共享」，无需展开菜单或再次确认停止。使用系统目录选择器选择本机目录后，在原共享板块内填写共享名、核对路径和权限提醒，点击「开始共享」即发布，不再打开独立编辑或确认窗口。重命名也在本页完成。只有手动选择的目录会发布；停止共享只撤销共享权限，不会删除本地文件。这不是同步，也不会共享下载目录。谁能看、谁能修改，由网络管理员设置；本机无法可靠列出所有获准的用户或判断他们的有效权限。

Windows 自带核心由当前登录用户的 TailNova 托盘按需提供实际文件服务。关闭主窗口或锁屏不影响共享；退出托盘、注销或断开该桌面会话会停止文件服务。请保留后台运行，需要登录后恢复共享可开启自启动。共享服务以普通用户权限访问目录，不以系统账户或提升后的管理员权限访问。

**别人共享给我的（三端）**：Windows 和 Linux 在同一「共享」板块，可直接查看只读 WebDAV 地址，点击旁边的「复制地址」，安卓在「设置 → Taildrive」复制同一个地址 `http://100.100.100.100:8080/`。在自己选择的 WebDAV 客户端（例如安卓 Material Files）中打开。TailNova 不提供远程目录浏览、盘符映射或挂载。安卓不发布本机目录；推荐使用与 APK 匹配的完整模块。

**第一次未开通怎么办？** 不需要将管理 API 令牌交给 TailNova。共享页内的首次教程以默认 JSON 编辑器为例：在顶层添加设备能力，在已有 grants 数组中添加 Taildrive 读写授权。保留原有网络和 SSH 规则。同一网络的设备可读取、修改或删除主动共享目录里的文件；未分享的目录不会开放。点击单独列出的配置文件网址后，浏览器才会打开官方「访问控制」页面。应用不会弹出开通向导或替你修改网络规则。共享页与其余页面采用同一套主题，跟随系统浅色与深色外观。管理员可按 [Tailscale 官方指引](https://tailscale.com/docs/features/taildrive#configure-taildrive)在管理台启用所选共享电脑和访问设备，并为需要的共享指定只读或读写。管理员处理后回到应用，点刷新/重试。共享页只在确认两项共享权限均未开通时显示 JSON 教程；正在检查或暂时无法确认权限时显示相应提示，不会把未知状态当作未开通。

**如何分辨结果**：目录为空只说明当前没有可见项目。单个目录拒绝访问，请联系共享者；连接中断、服务未启动或状态未知时先恢复连接再重试。更换账号或后端后重新刷新。

**绕行规则**：在「网络 → 绕行规则」设置最多 16 个目的 IPv4 地址或规范 CIDR，多个用逗号分隔，留空清除。选用自带核心及出口节点后，允许的匹配流量由系统本地路由发送；未使用出口节点时仅保存规则。Tailnet、服务地址及已接收子网路由不允许被绕开，强制出口策略下不会启用。PC 不提供端口、域名或程序级分流。自带核心的命令行等价操作是 `tailnova set --tailnova-bypass-routes=192.168.1.5/32`，用空值 `--tailnova-bypass-routes=` 清除；以当前用户实际网络为准。Android 在「网络 → 绕行规则」进入独立规则管理页，保留协议/端口和出口接口设置。

## 窗口大小

主窗口可自由拉伸，并支持高 DPI。宽屏时侧栏显示图标和文字，窄窗口自动仅显示图标（悬停可看说明），常用操作自适应排列。窗口较矮时内容可纵向滚动。两端以 `Ctrl+1` 至 `Ctrl+4` 切换页面，`F5` 刷新。

## 发送与接收

1. 两端登录同一账号并保持在线。在文件管理器复制文件或文件夹，或在其他应用复制文字、图片。
2. 在主页选择发送方式（自动保存）：默认「每次选择」会在每次发送时显示在线设备选择器，可按 `Esc` 取消，临时选择不会改变设备开关；「按勾选」则仅向已开启开关的设备发送。最多勾选 32 台，离线设备也可勾选，切换发送方式不会清空勾选；未勾选时提示先选择设备，不自动打开选择器。按 **Ctrl+Shift+Space**，或在主页、托盘点「发送剪贴板」，一次捕获剪贴板，各目标分别显示进度和结果。发送时已离线或不可用的设备单独失败，不会改发给未勾选设备，也不会等待上线后自动重发。文件发送使用相同方式。
3. 发送时会独立显示轻量浮动进度通知，包含排队、当前文件、真实已发送字节、可确定的百分比及实时传输速度；流式 ZIP 等总量未知时不会伪造百分比，缺少有效字节样本时不会估算速度。点「取消」可撤销排队任务或中断正在进行的发送，已送达的项目不会被撤回。点「隐藏」不会取消任务，可从主页或托盘「发送进度」重新查看后台任务（Windows 文件右键发送的独立通知可从任务栏恢复）。Windows 和支持 X11 的 Linux 桌面默认在工作区右下角浮动；Linux Wayland 下通知的位置和层级由桌面合成器管理。
4. 对方收到的文字会写入剪贴板；桌面锁屏期间照常接收文本，解锁后自动写入最新一条。图片以 PNG、文件夹以 ZIP 通过 Taildrop 发送，锁屏不影响自动收件。文件保存在系统下载目录的 `TailNova` 子目录，重名自动改名；可在「接收文件夹」更改。桌面直接通过自带核心的专用 LocalAPI 收发文件，无需驻留文件传输 CLI；文件夹按内容选择 ZIP 压缩或原样存储。**复制文件本身才会发送文件；复制路径只会发送文字。**

主窗口按四页组织功能；顶部全局「刷新」按钮（`F5`）在各页均可用，统一刷新连接状态、设备、网络设置及已打开的共享列表，不丢弃正在编辑的共享表单。关闭窗口会释放主窗口和状态订阅，但不会退出后台接收器；若要停止收发，从托盘选择「退出 TailNova」，会一起关闭主窗口和托盘进程；系统网络服务独立运行。开启「开机自启动」后，后台接收器会在当前用户登录桌面时启动。

| 操作 | Windows | Linux |
| --- | --- | --- |
| 选择设备 | 「每次选择」使用临时菜单；「按勾选」使用记忆的设备开关 | 「每次选择」使用临时列表；「按勾选」使用记忆的设备开关。Wayland 按需激活剪贴板读取表面 |
| 更改快捷键 | 在主页「设置快捷键」录入组合键，`Enter` 保存，`Esc` 取消 | 通过桌面的 `GlobalShortcuts` 门户设置，首次注册可能需要确认；桌面不支持时可改用托盘或命令 |
| 直接发送文件 | 托盘「发送文件」；也可用 `TailNova.exe --send-files` 指定文件 | 托盘「发送文件」；也可用 `tailnova --send-files` 指定文件 |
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

- **设备列表为空：** 在两端运行 `tailnova status`，确认同账号、无标签、受支持的平台。列表显示符合条件的其他 Windows、Linux 或 Android 设备（含离线设备）；只有在线且通过原有安全校验的设备才能收件。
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
