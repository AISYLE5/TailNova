# TailBridge for Windows

Windows x64 原生客户端，支持 Windows 10 1703 及以上版本和 Windows 11，无需 .NET 或额外的 C++ 运行库。请保留官方 Tailscale 客户端，先确认电脑和手机能通过 Taildrop 互传文件。

## 安装与使用

把 `TailBridge.exe` 放在固定目录，打开后点「安装插件」。可直接从旧版切换，保留默认设备和快捷键。替换同一路径的程序前，先等传输结束，再运行 `TailBridge.exe --stop`。点「卸载」会停止后台并清除默认设备和快捷键设置。

- **快捷键：** 在设置中选定默认设备后，按 **Ctrl+Shift+C** 直接发送当前剪贴板里的文字、图片、文件或文件夹。不读选区、不改写剪贴板，也不预览或确认。默认设备未设置或离线时不发送。
- **手动发送：** 设置中的「发送剪贴板」会预览内容和目标，按 Enter 发送、Esc 取消。也可把文件、文件夹或选中文字拖到官方 Tailscale 托盘图标。
- **手机端：** 首次刷入完整模块并重启，打开 TailBridge 授予 Root 权限。手机发文字用 TailBridge 的「发送文本」；接收 Windows 发来的文字由 Root 模块处理，无需让 APK 保持运行，主用户开机后首次解锁即可，之后锁屏和熄屏也会直接覆盖剪贴板。

## 传输说明

图片以 PNG、文件夹以 ZIP 通过 Taildrop 发送，不会写入手机剪贴板或移动源文件。文本与文件分别排队，队内按顺序发送，排队时请勿移动或修改源文件；退出后队列不会保留。

文本限 256 KiB（UTF-8），默认通过 TBCLIP2 加密传输，[显式配对](../../../docs/DEVELOPMENT.md#配对与撤销)后只接收配对设备的 TBCLIP3 文本，不新增监听端口。验证超时后不会自动重试。有效的入站文本会直接覆盖本机剪贴板；请确保同账号设备可信。已处理的协议文件移至 `%LOCALAPPDATA%\TailBridge\Consumed`。

## 构建与验证

在仓库根目录用 PowerShell 7 运行。需要 Go 1.26+、CMake 3.25+、Ninja、带 Windows UI Automation 头文件的 x64 MinGW-w64；测试另需 JDK 17+。

```powershell
./desktop/windows/Native/build.ps1 -Publish
./tests/windows-native/test.ps1
```

产物为 `dist/TailBridge.exe`；发布时被替换的旧文件备份到 `dist/_history/`。可用 `TailBridge.exe --check` 检查本机 Tailscale 和下载目录，退出码为 0 表示通过。该检查不注册快捷键、不访问剪贴板、不发送内容。
