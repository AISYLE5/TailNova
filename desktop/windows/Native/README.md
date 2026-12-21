# TailNova for Windows

Windows x64 原生客户端，支持 Windows 10 1703 及以上版本和 Windows 11，无需 .NET 或额外的 C++ 运行库。请保留官方 Tailscale 客户端，先确认电脑和手机能通过 Taildrop 互传文件。

## 安装与使用

把 `TailNova.exe` 放在固定目录，打开后点「安装插件」。首次使用请重新选择默认设备和快捷键。替换同一路径的程序前，先等传输结束，再运行 `TailNova.exe --stop`。点「卸载」会停止后台并清除默认设备和快捷键设置。

从旧版 TailBridge 升级时，运行 `TailNova.exe` 后点「重新安装」即可；旧接收器和旧自启项会自动清理。

- **快捷键：** 在设置中选定默认设备后，按 **Ctrl+Shift+C** 直接发送当前剪贴板里的文字、图片、文件或文件夹。不读选区、不改写剪贴板，也不预览或确认。默认设备未设置或离线时不发送。
- **手动发送：** 设置中的「发送剪贴板」会预览内容和目标，按 Enter 发送、Esc 取消。也可把文件、文件夹或选中文字拖到官方 Tailscale 托盘图标。
- **手机端：** 首次刷入完整模块并重启，打开 TailNova 授予 Root 权限。手机发文字用 TailNova 的「发送文本」；接收 Windows 发来的文字由 Root 模块处理，无需让 APK 保持运行，主用户开机后首次解锁即可，之后锁屏和熄屏也会直接覆盖剪贴板。

## 文件收件

运行 `TailNova.exe --get-files` 可收取一次文件，保存到 `%LOCALAPPDATA%\TailNova\Received`，重名时自动改名。运行 `TailNova.exe --auto-files on` 后，已安装的接收器会重启并通过官方 CLI 阻塞等待新文件。未安装时该选项在安装插件后生效。使用 `--auto-files off` 关闭。更改前请等待传输完成。默认关闭，避免与官方客户端同时收件。

## 传输说明

图片以 PNG、文件夹以 ZIP 通过 Taildrop 发送，不会写入手机剪贴板或移动源文件。文本与文件分别排队，队内按顺序发送，排队时请勿移动或修改源文件；退出后队列不会保留。

文本限 256 KiB（UTF-8），通过 Tailscale TCP 43821 直传。无需额外程序或配对。接收端仅在 Tailscale 网卡上监听。Windows 锁屏或会话断开时会释放端口，回到已解锁的桌面后自动恢复监听。若防火墙阻止连接，请仅允许对应应用、Tailscale 接口及受信任的对端地址，不要向公网开放端口。

同账号且可以访问端口的在线 Android 设备都能写入本机剪贴板。默认设备只影响发送。超时后不会自动重发，请先核对对方剪贴板。[连接与权限](../../../docs/DEVELOPMENT.md#剪贴板直传)

## 连接排查

1. 在官方 Tailscale 客户端确认两端已登录并在线。运行 `TailNova.exe --check` 检查本机网卡和节点地址。退出码 0 表示本机检查通过，命令不会访问剪贴板、注册快捷键或发送内容。
2. 文件能发、文本失败时，检查两端是否属于同一账号且无设备标签，确认 Windows 已解锁、Android 主用户已在开机后解锁过，再检查 TCP 43821。手机端可执行[运行检查](../../../docs/DEVELOPMENT.md#运行检查)。
3. 手动发送正常、快捷键无效时，检查默认设备是否在线，重新选择快捷键并保存。

## 构建与验证

在仓库根目录用 PowerShell 7 运行。互操作测试还需要 Go 1.27.4+。构建需要 CMake 3.25+、Ninja、带 Windows UI Automation 头文件的 x64 MinGW-w64。

```powershell
./desktop/windows/Native/build.ps1 -Publish
./tests/windows-native/test.ps1
```

产物为 `dist/TailNova.exe`。发布时被替换的旧文件备份到 `dist/_history/`。
