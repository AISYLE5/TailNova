# Windows 本地打包 / Windows local packaging

在 Windows x64 上从仓库根目录运行：

```powershell
.\builder\windows\package.cmd android
```

- `android`：签名 APK、精简模块 ZIP 和完整模块 ZIP。
- `apk`：仅签名 APK。
- `windows`：仅 Windows x64 桌面端。
- `all`：以上全部。双击 `package.cmd` 也是全量打包，完成后会暂停。

版本读取自 `module.prop`。成品和 SHA-256 校验清单写到 `dist/`，变化的同名旧产物先备份到 `dist/_history/`。临时文件放在 `build/package-*`。脚本不会安装应用、停止进程、提交或推送 Git，也不会发版。若同名版本的 EXE 正在运行，请先退出它再重新打包。

## 本机依赖

- Python 3.9+、JDK 17+（`python`、`java`、`javac` 在 PATH），以及 Git for Windows（`git` 在 PATH）。
- Android：优先使用 `build/android-14/` 中的构建工具及 `build/android-34/android.jar`；否则从 `ANDROID_SDK_ROOT` 或 `ANDROID_HOME` 查找 Build Tools 34.0.0 和 Platform 34。
- APK 签名：使用已有 `share-app/keystore/tailbridge.jks`，可通过 `TAILBRIDGE_KS_PASS` 提供密码。保持升级签名一致，不提交密钥。
- 模块：用 `build/go-sdk/go/bin/go.exe` 或 PATH 里的 Go 1.22+ 编译绕行工具。完整版从 `tailscale/bin/`、`builder/seed-bin/` 或 `build/` 复用已有的 ARM64 `tailscaled` 和 `jq`，不会重新编译或更新守护进程。`build/` 中对应文件名是 `tailscaled` 和 `jq-aarch64-linux-android`。
- Windows 桌面端需要 PowerShell 7、CMake 3.25+、Ninja 和 x64 MinGW-w64。详见 [TailBridge 原生构建说明](../../desktop/windows/Native/README.md#构建与验证)。

脚本会随 Git 仓库提供，但上述本机工具、预编译文件、签名密钥和产物不会随克隆带来。不要整删 `build/` 作为清缓存；没有在打包时，可删 `build/package-*` 和 `build/go-cache/`，保留工具和预编译文件。

## English summary

Run the command above from the repository root. The available targets are `android` (signed APK and both module ZIPs), `apk`, `windows`, and `all`. Output and SHA-256 manifests go to `dist/`. Changed artifacts are backed up before replacement. Nothing is installed, uploaded, or published.

Use Python 3.9+, JDK 17+, Git for Windows, Android Platform 34 and Build Tools 34.0.0, and your existing signing keystore. Android packaging also needs Go 1.22+ and existing ARM64 `tailscaled` and `jq` binaries. The desktop target uses the local or installed .NET SDK and offline references in `build/nuget/`. A fresh clone includes the packager, not its local SDKs, binaries, packages, or signing key.
