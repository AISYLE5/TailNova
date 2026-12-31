# TailNova 桌面客户端

Windows 和 Linux 使用相同的功能与页面组织。安装包自带 Tailscale 内核和 CLI，无需另装官方客户端。文件通过 Taildrop 传输，文本通过 TailNova 私有文本协议直传，文件夹通过 Taildrive 共享。

## 安装与运行

### Windows 安装

按系统架构选择 `TailNova-<版本>-amd64.exe` 或 `TailNova-<版本>-arm64.exe`，以管理员权限安装。开始菜单和桌面快捷方式按勾选创建；开始菜单固定需要系统支持和用户确认。可从快捷方式启动，或直接运行 `%ProgramFiles%\TailNova\TailNova.exe`。

在「设置 → 账号」登录自带内核。首次登录使用 TailNova 独立的节点身份。安装器和卸载器仅管理自身服务与当前安装的客户端。可直接运行新安装包覆盖升级；先结束进行中的传输、CLI 操作和核心更新。通过 Windows「已安装的应用」卸载，保留收件文件和节点身份；如需注销本设备账号，先执行 `tailnova logout`。

### Linux 安装

需要 systemd 249+、TUN、GTK 4.10+、libadwaita 1.4+ 和支持的 64 位 Linux 桌面环境。剪贴板需要有效的本地图形会话（X11 或 Wayland），不能在纯 SSH 终端中使用。

在 DEB 所在目录执行（实际版本按下载的文件名替换）：

```sh
dpkg --print-architecture
sudo apt install "./TailNova-1.0.0-$(dpkg --print-architecture).deb"
```

从应用菜单打开 TailNova，在「设置 → 账号」登录，或使用 `sudo tailnova up` 并按提示授权。若当前用户缺少内核管理或 Taildrop 权限，可由管理员设置操作员 `sudo tailnova set --operator="$USER"`；不要用 sudo 启动图形界面。

覆盖升级会替换内核及应用；原本运行的内核服务才会恢复。运行中的图形客户端检测到有效程序替换后重启，确认本地图形会话解锁时才恢复原可见窗口；不重放原发送任务。升级前请结束传输。卸载前自行停止自带服务，再运行 `sudo apt remove tailnova`。

### 官方服务冲突

| 平台 | TailNova 服务 | 官方 Tailscale 服务 |
| --- | --- | --- |
| Windows | `TailNovaCore` | `Tailscale` |
| Linux | `tailnova-core.service` | `tailscaled.service` |

TailNova 使用独立的服务、节点状态、LocalAPI 和网卡资源。官方服务实际活动时，自带内核拒绝启动或保护性停机；不会接管、停启、禁用、卸载或修改官方客户端，也不会在冲突消失后自动重启自身。

如需使用 TailNova，请手动停止官方服务，再启动自带服务：

```powershell
# Windows 管理员 PowerShell
Stop-Service -Name Tailscale
Start-Service -Name TailNovaCore
```

```sh
# Linux
sudo systemctl stop tailscaled.service
sudo systemctl start tailnova-core.service
```

主页的恢复提示可复制对应命令，不代为执行。运行机制见[架构](../docs/ARCHITECTURE.md)。

## 工作区

| 页面 | 功能 |
| --- | --- |
| 主页 | 查看连接、账号和设备接收能力，选择发送方式、发送剪贴板或文件 |
| 网络 | 出口节点、绕行、子网路由、DNS 与安全、管理控制台 |
| 共享 | 管理共享文件夹；按权限提供 WebDAV 地址或配置指引 |
| 设置 | 账号、本机 IPv4/IPv6、登录时自启动、接收文件夹、快捷键、应用及内核版本 |

主窗口支持缩放、深浅主题、中英文及高 DPI；窄窗自动折叠侧栏，正文单列滚动并保留各页位置。顶部可查看发送进度或刷新状态，不丢弃正在编辑的共享表单。

关闭主窗口不退出托盘与后台收发；托盘「退出 TailNova」才停止桌面收发，系统网络服务独立运行。开启「开机自启动」后，后台接收器在当前用户登录桌面时启动。

## 发送与接收

### 发送方式

- **每次选择（默认）：** 发送时仅列出在线且支持当前内容的设备；取消不创建任务，临时选择不改变已保存目标。
- **按勾选：** 向保存的目标发送，离线或无法接收的勾选设备在入队前跳过；未勾选时提示先选择设备。每个账号最多记忆 32 台设备，可保留离线设备的勾选。

文件能力取决于 Taildrop 权限；私有文本要求在线、同账号、无标签且支持当前协议的 Windows/Linux/Android 对端，UTF-8 文本最大 256 KiB。文本在 Tailscale 隧道内传输，不自动重发未确认的请求。

使用主页、托盘的「发送剪贴板」「发送文件」，或默认建议快捷键 Ctrl+Shift+Space。Windows 在「设置 → 设置快捷键」录入组合键；Linux 使用桌面 GlobalShortcuts 门户，不支持时可使用托盘或命令行。

### 传输进度

剪贴板图片转换为 PNG，文件夹以 ZIP 发送。复制文件本身才会发送文件；复制路径只发送文本。每批发送固定一份内容及当前账号、会话，逐目标独立校验、排队和确认。

进度窗口显示排队、跳过目标、当前文件、真实已发送字节及可测传输速率；总量未知时不估算百分比。隐藏或关闭进度窗口不取消任务。取消不会撤回已送达的内容。Windows 和支持 X11 的 Linux 桌面默认在工作区右下角显示浮动进度；Wayland 由合成器决定位置及层级。

### 自动接收

收到文本时，若桌面已锁定则暂存最新一条，确认解锁且节点及会话仍有效后写入剪贴板。未知会话状态不会触发自动写入。

文件默认保存到系统下载目录的 `TailNova` 子目录，可在「设置 → 文件与剪贴板」更改。重名不覆盖。按稳定收件项 ID 进行持久确认；中断后仅恢复对应事务，结果不明时保留源项、继续处理其他收件，不按名称删除或盲目重复导出。若确认前移动或改名目标文件可能无法恢复确认，请先核对源项与已落盘文件。

## 网络设置

网络页管理出口节点及局域网访问、绕行规则、发布/接受子网路由、接受 Tailscale DNS、阻止入站连接，以及内核支持的 Tailscale SSH 和 Web 客户端。配置只针对当前自带内核，提交后以核心确认值为准。

发布子网时输入逗号分隔的 IPv4/IPv6 CIDR 网段，留空停止发布子网。出口节点及子网路由发布需管理台批准或符合自动批准策略；本机不能同时作为出口节点并使用其他出口节点。Linux 没有相应管理权限时需系统授权，不应以 root 启动图形界面。

绕行规则在「网络 → 绕行规则」管理；Windows 支持双栈地址级分流，Linux 另支持协议、端口和范围。可指定系统默认出口或实际接口，按本机网络与激活条件生效；受管理策略及受保护路由优先。CLI 的 `tailnova set --tailnova-bypass-rules` 参数接受 JSON 规则数组（空数组清空）。规则格式、适用限制及事务条件见[模块配置](../docs/DEVELOPMENT.md#模块配置)。

## Taildrive 共享文件夹

共享页按能力显示共享列表、WebDAV 地址或配置指引。只在确认两项能力均未开通时显示授权教程；连接或内核状态未知时先刷新，不把未知状态当作未开通。

- **发布文件夹（Windows/Linux）：** 使用系统选择器选择目录，在当前页填写共享名并开始共享。重命名只修改共享名，不修改磁盘目录名；停止共享需确认，仅撤销发布，不删除本地文件。
- **访问共享（三端）：** 通过外部 WebDAV 客户端打开 `http://100.100.100.100:8080/`。Windows/Linux 可自行映射或挂载，TailNova 不内置远程文件浏览器、盘符映射或挂载；Android 只能访问远端共享，不发布本地目录。
- **管理权限：** 按 [Tailscale 官方指引](https://tailscale.com/docs/features/taildrive#configure-taildrive) 配置设备能力和 grants，保留现有网络及 SSH 规则，按需限制只读或读写权限。授权读写的设备可能修改或删除共享内容。应用不会自动修改 Tailnet 策略，不需要管理 API 令牌。

Windows 的文件服务由当前登录用户的托盘按需提供，以普通用户权限访问目录。关闭主窗口或锁屏不影响共享；退出托盘、有效会话失效、切换账号或撤销最后一项共享时停止文件服务。Linux 使用内核的上游文件服务。跨平台的权限与实现边界见[架构](../docs/ARCHITECTURE.md#taildrive)。

## 命令行与更新

网络 CLI `tailnova status`、`tailnova ip -4`、`tailnova down` 分别查询状态、地址及断开连接；Linux 管理操作可能需要 sudo。

桌面程序的命令如下（Windows 示例在安装目录运行）：

| 操作 | Windows PowerShell | Linux |
| --- | --- | --- |
| 打开工作区 | `.\TailNova.exe` | `tailnova gui` |
| 后台运行 | `.\TailNova.exe --background` | `tailnova --background` |
| 发送剪贴板 | `.\TailNova.exe --send-clipboard` | `tailnova --send-clipboard` |
| 发送指定文件 | `.\TailNova.exe --send-files "C:\Files\hello.txt"` | `tailnova --send-files ~/Documents/hello.txt` |
| 检查内核与网卡 | `.\TailNova.exe --check` | `tailnova --check` |
| 退出桌面程序 | `.\TailNova.exe --quit` | `tailnova --quit` |

「TailNova 版本」检查应用发布版本；「Tailscale 内核」检查独立核心。使用 `tailnova update --check` 查询核心更新，在 Windows 管理员终端执行 `tailnova update`，Linux 执行 `sudo tailnova update` 安装核心。中断恢复及签名约束见[核心更新与发布](../docs/CORE-UPDATES.md)。

用户设置位于 Windows `HKCU\Software\TailNova\Clipboard` 或 Linux XDG 配置路径（通常 `~/.config/tailnova/config.ini`）；Linux 自启动项通常位于 `~/.config/autostart/tailnova.desktop`。

## 常见问题

- **设备或发送目标不可用：** 先核对双方 `tailnova status`、登录和在线状态，再查看文件/文本接收能力。
- **文本未收到：** 确认对端 TailNova 运行、会话有效且 TCP 43821 可经 Tailnet 访问。未确认写入时先与对方核对内容，不盲目重发。仅允许可信设备访问，不向外部网络暴露该端口。
- **文件未找到：** 检查「接收文件夹」、目标目录权限及收件状态，避免多个程序同时操作同一个核心收件箱。
- **Linux 托盘不可见：** 检查桌面 StatusNotifierItem 支持；GNOME 可使用 AppIndicator 扩展。

## 构建与测试

从仓库根目录运行。各桌面打包目标均生成 amd64 和 arm64 两件安装包及 SHA-256 清单。依赖、种子及缓存见[开发指南](../docs/DEVELOPMENT.md#构建)和[本地打包工具](../tools/README.md)。

### Windows 构建

```powershell
python tools/package.py windows
python tests/run.py desktop
pwsh -NoProfile -File tests/desktop/windows/test.ps1 -FixturesOnly
```

### Linux 构建

```sh
python3 tools/package.py linux
python3 tests/run.py desktop
```

仅开发本机 GUI 时，可使用对应平台的原生构建入口，不必生成双架构安装包。可通过 `TAILNOVA_JOBS` 与 `GOMAXPROCS` 限制构建并行度。测试范围与专用设备验收见[测试指南](../tests/README.md)。
