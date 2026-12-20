# Windows 本地打包

在 Windows x64 上从仓库根目录运行：

```powershell
.\tools\windows\package.cmd android
```

- `android`：签名 APK、精简模块 ZIP 和完整模块 ZIP。
- `apk`：仅签名 APK。
- `windows`：Windows x64 桌面端。
- `all`：以上全部。双击 `package.cmd` 也是全量打包，完成后会暂停。

版本读取自 [`android/module/module.prop`](../../android/module/module.prop)。成品和 SHA-256 校验清单写到 `dist/`，变化的同名旧产物先备份到 `dist/_history/`。临时文件放在 `build/package-*`。脚本不会安装应用、停止进程、提交或推送 Git，也不会发版。若同名版本的 EXE 正在运行，可使用 `python tools/windows/package.py all --subdir abi2` 输出到 `dist/abi2/`。

## 使用本地核心

`android` 和 `all` 会重新编译 APK 和原生监督进程。默认打包已有核心，修改 Go 桥接后请先按[开发指南](../../docs/DEVELOPMENT.md#环境与输入)重新构建。以下示例假设已将新核心解压到 `build/local-core/tailscaled`，请按实际路径调整。

```powershell
$env:TS_ANDROID_CORE = (Resolve-Path .\build\local-core\tailscaled).Path
.\tools\windows\package.cmd android
```

该变量仅影响完整包。精简包安装时从更新源获取核心，无法用于验证本地核心改动。

## 本机依赖

- Python 3.9+、JDK 17+（`python`、`java`、`javac` 在 PATH），以及 Git for Windows（`git` 在 PATH）。
- Android：优先使用 `build/android-14/` 中的构建工具及 `build/android-34/android.jar`；否则从 `ANDROID_SDK_ROOT` 或 `ANDROID_HOME` 查找 Build Tools 34.0.0 和 Platform 34。
- APK 签名：使用已有 `android/app/keystore/tailbridge.jks`，也可用 `TAILBRIDGE_KEYSTORE` 指定密钥文件，用 `TAILBRIDGE_KS_PASS` 提供密码。保持升级签名一致，不提交密钥。
- APK 默认用 R8 压缩。设置 `TAILBRIDGE_R8=0` 可对照 D8 构建。
- 原生监督进程使用 Android NDK r27d，设置 `ANDROID_NDK_HOME` 或放在 `build/android-ndk-r27d`。
- 模块：要求定制核心返回 `TailBridge-ABI-2`。完整版使用 `build/seed-bin/tailscaled-arm64` 和 `build/seed-bin/jq-arm64`，不会重新编译守护进程。设置 `TS_ANDROID_CORE` 可用指定的 ARM64 可执行文件替代默认核心。
- Windows 桌面端需要 PowerShell 7、CMake 3.25+、Ninja 和 x64 MinGW-w64。详见 [TailBridge 原生构建说明](../../desktop/windows/Native/README.md#构建与验证)。

脚本会随 Git 仓库提供，但上述本机工具、预编译文件、签名密钥和产物不会随克隆带来。测试命令见[开发指南](../../docs/DEVELOPMENT.md#运行测试)。
