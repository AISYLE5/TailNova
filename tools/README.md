# 本地打包

## 目录

- `package.py`：统一打包入口。
- `android/package.py` 和 `android/module-files.txt`：构建 APK 和 Android 模块；`android/core/` 存放核心移植脚本、补丁和 Go 桥接代码。
- `desktop/package.py`：构建 Windows 和 Linux 安装包；同目录的 `core.py`、`updater.py`、`release.py`、`update_core.py` 分别负责核心缓存、更新器、发布资产和版本锁定。
- `build_support.py`：两端打包共用的路径和命令执行函数。

## 打包入口

在仓库根目录运行：

```powershell
python tools/package.py all
```

| 目标 | 产物 |
| --- | --- |
| `all`（默认） | APK、两种 Android 模块、本机桌面端的 amd64 和 arm64 安装包，以及校验清单 |
| `android` | APK、精简模块、完整模块和校验清单 |
| `apk` | 仅签名 APK 和校验清单 |
| `windows` | Windows x64 / ARM64 桌面端 EXE 和校验清单（仅 Windows 可构建） |
| `linux` | Linux amd64 和 arm64 两份 DEB 安装包及校验清单（仅 Linux 可构建） |

- 应用版本统一读取自 [`android/module/module.prop`](../android/module/module.prop)，使用稳定 `x.y.z` 格式（每段不超过 65535）；桌面 GUI、Windows PE 版本资源与 Linux `--version` 使用同一 CMake 版本来源。成品和 SHA-256 校验清单写到 `dist/`，变化的同名旧产物先备份到 `dist/_history/`，每次打包使用独立暂存目录，全部产物写入成功后清理；失败时保留现场。
- 仅传目标名；不传等同于 `all`。桌面目标固定构建两种架构，需备齐本机和交叉编译工具链。
- 脚本不会安装应用、停止进程、提交或推送 Git，也不会发版。
- 本入口只打包成品，不会重新编译网络核心。修改 Go 桥接或移植补丁后，先按[开发指南](../docs/DEVELOPMENT.md#环境与输入)重新构建核心。

## 本地构建目录

`build/` 是本机工作区，不随仓库发布：

| 路径（相对于 `build/`） | 用途 |
| --- | --- |
| `work/packages/` | 每次打包独占的暂存目录；失败时按控制台打印的路径排查 |
| `work/tests/` | 测试夹具和需要保留的失败现场；依赖 Unix 文件权限的安装测试使用系统临时目录 |
| `diagnostics/screenshots/{windows,linux}/`、`diagnostics/logs/`、`diagnostics/tools/` | 截图、验证日志和本地诊断小工具 |
| `native/`、`native-arm64/`、`linux/`、`linux-arm64/` | 发布 CMake 构建目录，包含与绝对路径绑定的缓存；不要直接搬动 |
| `windows-tests-amd64/`、`windows-tests-arm64/`、`linux-tests/`（交叉测试另加架构后缀） | 独立原生测试构建，测试宏和二进制不会覆盖发布产物 |
| `android-14/`、`android-34/`、`android-ndk-r27d/`、`toolchain/` | Android 工具和平台文件、NDK、Go 与交叉工具链 |
| `seed-bin/`、`core-updater/` | 构建所需的核心种子及更新器缓存 |

打包完成的文件在仓库根目录的 `dist/`，不在 `build/`。

## 使用本地核心

在同一份仓库中运行 `tools/android/core/build-binaries.sh` 成功后，已校验的核心会自动写入默认位置，下次打包无需设置环境变量。若使用其他已核验的核心，先解出 `tailscaled`，再设置 `TS_ANDROID_CORE` 指向单个 ARM64 核心文件；默认使用 `build/seed-bin/tailscaled-arm64`。

```powershell
$env:TS_ANDROID_CORE = (Resolve-Path .\build\local-core\tailscaled).Path
python tools\package.py android
```

```sh
TS_ANDROID_CORE=build/local-core/tailscaled python tools/package.py android
```

该变量仅影响完整包。精简包安装时从更新源获取核心，无法用于验证本地核心改动。可用 `python tests/android/check_core.py dist --seed build/seed-bin/tailscaled-arm64` 只读验证本地核心发布候选，添加 `--module dist/TailNova-<version>-full.zip` 可同时验证完整模块内嵌核心。

## 本机依赖

- Python 3.9+、JDK 17+（`java`、`javac`、`keytool` 在 PATH），以及 Git；Windows 另需 Git for Windows 提供的 `sh`。
- Android：优先使用 `build/android-14/` 中的构建工具和 `build/android-34/android.jar`；否则从 `ANDROID_SDK_ROOT` 或 `ANDROID_HOME` 查找 Build Tools 34.0.0 和 Platform 34。Linux 未设置时默认使用 `~/Android/Sdk`。
- APK 签名：默认使用已有 `android/app/keystore/tailnova.jks`，缺失时自动生成；也可用 `TAILNOVA_KEYSTORE` 指定一个必须存在的密钥文件，用 `TAILNOVA_KS_PASS` 提供密码（默认 `tailnova`）。保持升级签名一致，不提交密钥。
- APK 默认用 R8 压缩。设置 `TAILNOVA_R8=0` 可对照 D8 构建。
- 原生监督进程使用 Android NDK r27d，设置 `ANDROID_NDK_HOME` 或放在 `build/android-ndk-r27d`。脚本按宿主系统选择 `windows-x86_64` 或 `linux-x86_64` 工具链。
- 模块：在编译 APK 前检查 Android ARM64 核心的 `TailNova-ABI-1`、上游 WebDAV 服务、网络配置接口及当前 Android 核心更新清单地址，并拒绝含有旧版内置文件浏览器或自定义网络健康功能的核心。完整版使用 `build/seed-bin/tailscaled-arm64` 或 `TS_ANDROID_CORE`，不会重新编译守护进程。
- Windows 桌面端需要 PowerShell 7、CMake 3.25+、Ninja、NSIS 和适配目标架构的 MinGW-w64（ARM64 使用 LLVM-MinGW）。zlib 使用固定 SHA-256 校验，本地候选缓存验证后才复用；下载先保存到同一构建目录的临时文件，校验成功才替换缓存，不依赖外部下载器。详见 [Windows 构建](../desktop/README.md#windows-构建)。
- Linux 桌面端需要 CMake 3.20+、Ninja、pkg-config、GTK4 4.10+、libadwaita 1.4+、GLib/GIO 和 zlib 的开发包，以及 `dpkg-dev`（含 `dpkg-shlibdeps`）。详见 [Linux 构建](../desktop/README.md#linux-构建)。

脚本会随 Git 仓库提供，但上述本机工具、预编译文件、签名密钥和产物不会随克隆带来。测试命令见[开发指南](../docs/DEVELOPMENT.md#运行测试)。


## 桌面核心与离线种子

发布构建需要 Go（与锁定版本的上游 go.mod 一致），Windows 另需 NSIS 的 makensis。首次构建联网，安装及使用种子重新打包无需联网；登录仍需连接 Tailscale 控制服务器。用 `python tools/desktop/core.py windows amd64` 或 `python3 tools/desktop/core.py linux amd64` 预生成种子，Linux 另支持 arm64。缓存位于 `build/seed-bin/desktop/<lock-id>/<os>-<arch>`，出包前检查架构、锁和各文件 SHA-256。缓存是受信构建输出，请勿接收不可信来源的种子和清单。核心缓存键、实际源码注入和覆盖路径由同一清单生成，构建与回归测试共用 exact overlay 校验。运行 `python tools/clean_build_cache.py` 可预览过期的核心与更新器缓存；确认没有打包任务后加 `--apply` 清理。保留当前版本和每个目标的最近上一版本，不删除不完整缓存、发布文件或 `_history`。

`desktop/core-lock.json` 锁定源码模块的校验值及上游 Wintun 固定版本。升级时先用 `python tools/desktop/update_core.py <稳定版本>` 检查新锁，确认后加 `--write`，重新运行两个平台的 `tools/package.py` 并测试。完整安装包携带同版本 CLI 和守护进程，不在用户机器上执行后台在线自更新。系统服务保留节点状态；Debian 包版本同时含应用及核心版本。Windows/Linux 共享的 CLI 与绕行补丁位于 `desktop/common/core-cli-overlay.json` 和 `desktop/common/core-bypass-overlay.json`，平台专属补丁仍放在各平台 `core-overlay.json`。更新桌面锁不会更改 Android feed。
离线验证种子、打包及缓存安全性：`python tests/run.py packaging`。现有全部安装包只读校验：`python tests/run.py artifacts`。Linux DEB 深层静态检查：`python3 tests/packaging/desktop-core-smoke.py dist/TailNova-<version>-amd64.deb`；在专用 Linux VM 中附加 `--vm-daemon` 才运行包内守护进程的空状态私有 socket 测试，无需登录、安装服务或配置真实网卡。详见[测试指南](../tests/README.md)。


## 桌面核心独立发布

见 [核心更新与发布](../docs/CORE-UPDATES.md)。完整安装包仍含离线种子，用户可在界面里检查更新，或使用 `tailnova update`，无需重新安装桌面程序。核心独立 ZIP 与 feed 使用流式文件读写和 SHA-256 校验，拒绝超过更新器上限的资产。

Windows ARM64：`python tools/package.py windows`（需 LLVM-MinGW AArch64 工具链）；独立更新包命令：`python tools/desktop/release.py build windows arm64 1 dist/core-v1.106.6-r1`。
