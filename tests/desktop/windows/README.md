# Windows 桌面测试

从仓库根目录在 PowerShell 7 中运行：

```powershell
pwsh -NoProfile -File tests/desktop/windows/test.ps1
pwsh -NoProfile -File tests/desktop/windows/test.ps1 -SkipBuild
pwsh -NoProfile -File tests/desktop/windows/test.ps1 -FixturesOnly
```

默认构建本机架构的原生测试程序，并在 Windows PowerShell 中运行六项隔离安装夹具以及 Go 用户文件服务测试；此外验证更新器、原生界面/菜单、文件与文本传输及 Go/C++ 协议互操作（包括共享 Unicode ZIP 夹具）。

- `-SkipBuild`：使用已有原生测试二进制。
- `-FixturesOnly`：仅运行六项 PowerShell 夹具及 Go 文件服务测试，不构建原生应用。
- Go 来自 `GO`、PATH 或仓库缓存的工具链；文件服务测试需要已验证并缓存的锁定 Tailscale 模块。Windows AMD64 的文件服务与 bridge 测试启用 Go race detector。

## 隔离要求

默认测试使用临时文件树、GUID 范围内注册表、命名事件、模拟服务操作和私有桌面；不安装或卸载 TailNova，不更改真实 PATH、开始菜单、SCM、网络或账号。入口暂时清除专用实机测试环境变量，结束时恢复调用者环境。

原生测试构建位于 `build/windows-tests-amd64` 或 `build/windows-tests-arm64`，与发布 GUI 和 CMake 缓存隔离。失败的原生传输及 Go 互操作夹具保留在 `build/work/tests/`。

## 制品静态检查

已有安装包、对应本机 GUI、核心种子及更新器时可执行（版本及架构按实际制品替换）：

```powershell
python tests/desktop/windows/package-arch.py amd64 dist/TailNova-1.0.0-amd64.exe
```

支持 arm64，另可用 `--release` 指定核心候选目录。该检查不构建、下载或安装，也不查询真实 SCM。

## 专用测试机验收

以下 E2E 用例不属于默认测试。仅在专用 Windows VM 或测试机运行；需准备安装器工具链、原生构建与核心制品，以及可只读核查的官方或自带后端服务。用例重定向安装路径及注册表，模拟服务修改，但实际执行 NSIS、临时注册表和快捷方式操作，并读取真实服务状态。

```powershell
python tests/desktop/windows/installer-e2e.py --dedicated-test-machine
```

必须显式传入 `--dedicated-test-machine`，不得用 Python -O 禁用断言。验收静默安装、失败修复及回滚、关闭运行中的相关客户端、卸载，并核对官方服务及无关客户端不受影响。

在可恢复快照的专用环境人工检查安装向导、可选快捷方式、完成页操作、开始菜单固定的授权，以及打开已有窗口的行为。默认 `start-pin-menu-test.exe --signals` 用例只操作隔离的命名事件。

更新器的实际安装服务/归档集成默认关闭；仅在专用环境按对应 Go 测试的显式启用条件单独运行，不通过默认 test.ps1。
