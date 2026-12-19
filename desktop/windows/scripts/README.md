# TailBridge for Windows：纯脚本版

无需安装 TailBridge 原生客户端。脚本和文件保存在：

```text
%LOCALAPPDATA%\TailBridge\
├── TailBridge.Common.ps1       # 日志和 CLI 路径
├── Send-ToTailscalePeer.ps1     # 文件资源管理器右键发送
├── Receive-TailscaleFiles.ps1   # 接收文件，支持持续监听
├── Install-TailsBridge.ps1      # 注册右键菜单和接收任务
├── logs\                       # send.log、receive.log
└── Received\                   # 收到的文件
```

## 安装

将本目录下四个 PowerShell 脚本复制到 `%LOCALAPPDATA%\TailBridge\`。以普通用户身份打开 PowerShell，运行：

```powershell
Set-ExecutionPolicy -Scope CurrentUser -ExecutionPolicy RemoteSigned
& "$env:LOCALAPPDATA\TailBridge\Install-TailsBridge.ps1" -InstallReceiveWatcher
```

安装脚本会创建所需目录、为文件和文件夹添加 **Send to Tailscale peer** 右键菜单，并注册计划任务 `TailBridge Receive Watcher`。任务在登录时启动，用 `tailscale file get --loop` 等待并自动接收文件。

## 发送文件或文件夹

在文件资源管理器中右键点击文件或文件夹，选择 **Send to Tailscale peer**，再选择在线设备。只有一台设备在线时会自动选中。脚本使用 `tailscale file cp` 发送。

## 接收文件

安装时使用 `-InstallReceiveWatcher` 即可自动接收。也可以手动接收一次：

```powershell
& "$env:LOCALAPPDATA\TailBridge\Receive-TailscaleFiles.ps1"
```

不使用计划任务时，可启动持续监听：

```powershell
& "$env:LOCALAPPDATA\TailBridge\Receive-TailscaleFiles.ps1" -Watch
```

收到的文件保存在 `%LOCALAPPDATA%\TailBridge\Received\`。

## 日志

发送和接收日志位于 `%LOCALAPPDATA%\TailBridge\logs\`。遇到问题时可先查看日志。

## 卸载

删除以下注册表项：

```text
HKEY_CURRENT_USER\Software\Classes\*\shell\Send to Tailscale peer
HKEY_CURRENT_USER\Software\Classes\Directory\shell\Send to Tailscale peer
```

如果注册了计划任务 `TailBridge Receive Watcher`，请删除该任务。需要保留收到的文件时，先备份 `Received\`，再删除 `%LOCALAPPDATA%\TailBridge\`。
