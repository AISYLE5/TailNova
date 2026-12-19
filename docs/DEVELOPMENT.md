# 开发指南

[中文使用说明](../README.md) · [English README](README.en.md) · [Windows 打包指南](../tools/windows/README.md)

以下命令均在仓库根目录运行。Windows 上打包 Android 模块可直接执行 `.\tools\windows\package.cmd android`，全量构建将参数换成 `all`。构建结果写入 `dist/`。

## 修改代码

| 目录 | 用途 |
| --- | --- |
| [android/app/src/main](../android/app/src/main/) | TailBridge 的 Manifest、Java 源码和资源。应用使用 Android SDK 直接构建。 |
| [android/app/src/test](../android/app/src/test/) | 可在普通 JVM 上运行的单元测试。 |
| [android/module](../android/module/) | Magisk 和 KernelSU 模块的安装文件、启动脚本和设备端服务。 |
| [android/bypass](../android/bypass/) | 绕行工具及其 Linux 测试，有独立的 Go 模块。 |
| [desktop/windows/Native](../desktop/windows/Native/) | Windows 原生客户端及 CMake 构建入口。 |
| [desktop/windows/scripts](../desktop/windows/scripts/) | 独立的 PowerShell 文件传输脚本。 |
| [desktop/linux](../desktop/linux/) | 从上游保留的 Linux 桌面脚本，本分支暂不维护。 |
| [tools](../tools/) | 模块打包脚本、[守护进程移植补丁](../tools/daemon/)和 [Windows 打包工具](../tools/windows/)。 |
| [tests](../tests/) | 测试入口、接收脚本测试、Windows 原生测试及跨平台互操作用例。 |

## 模块与发布

版本来自 [android/module/module.prop](../android/module/module.prop)。在模块目录中新添安装文件时，将其相对路径加入 [tools/module-files.txt](../tools/module-files.txt)。Windows 和 Linux 打包工具共用这份清单。清单中的路径直接对应 ZIP 内的路径，例如 `android/module/service.sh` 打包为 `service.sh`。APK、DEX、可执行文件和许可文件由打包脚本单独加入。

客户端通过固定网址读取根目录的 [update.json](../update.json) 和 [tailscale-latest.json](../tailscale-latest.json)。模块更新清单指向 [更新记录](CHANGELOG.md)。打包脚本将 [第三方声明](THIRD-PARTY-NOTICES.md) 放在 ZIP 根目录。发布工作流位于 [.github/workflows](../.github/workflows/)，辅助脚本位于 [.github/tools](../.github/tools/)。

## 本地构建

- 在 Linux 上运行 `./tools/build-module.sh --full` 打包完整模块，运行 `./tools/daemon/build-binaries.sh` 构建守护进程。
- 完整模块使用 `build/seed-bin/tailscaled-arm64` 和 `build/seed-bin/jq-arm64`。请在打包前核验这两个文件。
- 本地 APK 签名密钥位于 `android/app/keystore/tailbridge.jks`。请备份密钥，升级时沿用同一把密钥。

## 运行测试

安装 JDK 17 或更高版本后，在 Bash 或 Git Bash 下运行以下命令。第一条运行应用单元测试，第二条使用本地样例测试模块的剪贴板接收逻辑，第三条测试下载校验、文件去重与更新策略。

```sh
sh tests/android.sh
sh tests/clipboard/receive.sh
sh tests/module.sh
```

安装对应模块后，可通过 USB 将 tests/android-network.sh 经标准输入交给手机 Root shell，验证连接类型、健康检查和更新清单的模拟数据。

在 Linux 上使用 Go 1.22 或更高版本运行绕行工具测试。

```sh
go -C android/bypass test ./...
```

在 Windows 上准备好[原生构建工具](../desktop/windows/Native/README.md#构建与验证)后，用 PowerShell 7 运行以下命令。它会先运行 Windows 原生测试和 Java 互操作测试，找到 Android SDK 34 时还会验证 Android 设备选择逻辑。

```powershell
.\tests\clipboard\test.ps1
```
