# 本地打包工具

统一入口为 [package.py](package.py)。开发环境见[开发指南](../docs/DEVELOPMENT.md)，正式签名、核心候选与发布流程见[核心更新与发布](../docs/CORE-UPDATES.md)。本地打包不安装制品、不推送 Git，也不发布 Release。

## 目录

| 路径 | 职责 |
| --- | --- |
| `package.py`、`build_support.py` | 统一版本、目标、构建辅助和制品输出 |
| `android/package.py`、`android/module-files.txt` | APK、Android 模块及文件清单 |
| `android/core/`、`common/core/` | Android 核心移植、候选构建及共享核心注入代码 |
| `desktop/core.py`、`desktop/updater.py` | 桌面核心、独立更新器及缓存 |
| `desktop/package.py`、`desktop/release.py`、`desktop/update_core.py` | 桌面安装包、核心候选及构建锁 |
| `core_sign.py`、`install_manifest.py`、`release.py` | 正式候选准备、签名与验证 |
| `core_release.py`、`app_publish.py` | 核心资产及应用发布阶段的检查与发布 |

## 打包入口

从仓库根目录执行 `python tools/package.py all`（Linux 可用 python3）。省略目标等于 all。

| 目标 | 制品 |
| --- | --- |
| all | APK、完整与精简 Android 模块、本机桌面端两种架构安装包 |
| android | APK、完整与精简模块 |
| apk | APK |
| windows | amd64 和 arm64 EXE，仅 Windows 宿主 |
| linux | amd64 和 arm64 DEB，仅 Linux 宿主 |

版本来自 [module.prop](../android/module/module.prop)，格式及平台约束见[版本与接口](../docs/DEVELOPMENT.md#版本与接口)。

目标全部构建成功后写入 `dist/`，校验并更新本版本的平台及聚合 SHA-256 清单。同名旧产物内容发生变化时备份至 `dist/_history/`。每次构建使用独立暂存目录，失败时保留现场。

Android 模块直接使用已验证核心种子，不重编译 Go 核心；桌面安装包在核心或更新器缓存未命中时会重新构建。修改核心源码及移植补丁后，应构建并核验配套种子再打包。

## 本地构建目录

`build/` 是本机工作区，不随源码提交。

| 路径（相对于 build/） | 内容 |
| --- | --- |
| `work/packages/`、`work/tests/` | 独立打包暂存区、测试夹具及失败现场 |
| `native/`、`native-arm64/`、`linux/`、`linux-arm64/` | 原生发布 CMake 构建目录（缓存与路径绑定） |
| `windows-tests-amd64/`、`windows-tests-arm64/`、`linux-tests/` | 原生测试构建，与发布构建隔离 |
| `android-14/`、`android-34/`、`android-ndk-r27d/`、`toolchain/` | 本地 Android 构建工具、SDK/NDK、Go 及交叉工具链 |
| `seed-bin/`、`core-updater/` | 核心种子与更新器缓存 |

## 使用本地核心

在 Linux/WSL 调用 [build-binaries.sh](android/core/build-binaries.sh) 构建 Android ARM64 核心；默认读取构建锁，可显式指定稳定上游标签和修订。脚本核验 Go 模块及 Git 来源；若模块代理缺失仓库或标签信息，则核对上游标签。离线指定 `TAILNOVA_UPSTREAM_COMMIT` 时，应为独立核验的完整提交哈希（带注释的标签取其指向的提交），且所需模块及依赖已缓存。

构建成功后种子为 `build/seed-bin/tailscaled-arm64`。使用其他已验证的 ARM64 `tailscaled` 时，设置 `TS_ANDROID_CORE` 后执行打包：

```powershell
$env:TS_ANDROID_CORE = (Resolve-Path .\build\local-core\tailscaled).Path
python tools/package.py android
```

```sh
TS_ANDROID_CORE=build/local-core/tailscaled python tools/package.py android
```

上述路径应替换为实际核心文件。复制时同时带上构建生成的同名附件，例如 `tailscaled.json` 与 `tailscaled.LICENSE`。前者用于核对构建输入与核心内容，后者包含项目、上游核心及依赖声明。该种子用于完整模块；精简模块安装时从公开核心清单获取核心，不能验证本地核心改动。

候选归档及种子验证：

```sh
python tests/android/check_core.py dist --seed build/seed-bin/tailscaled-arm64
```

追加 `--module` 及实际完整模块路径可一并验证内置核心。发布构建的版本选择、修订及签名见[Android 核心](../docs/CORE-UPDATES.md#android-核心)。

## 本机依赖

各目标的依赖及版本见[开发指南](../docs/DEVELOPMENT.md#环境与输入)。以下环境变量用于指定本机工具和构建输入：

| 变量 | 用途 |
| --- | --- |
| `ANDROID_SDK_ROOT` / `ANDROID_HOME` | SDK 路径（Platform 34、Build Tools 34.0.0）；本地 build 工具存在时优先使用 |
| `ANDROID_NDK_HOME` | Android NDK r27d |
| `TAILNOVA_R8` | 默认 R8，设为 0 改用 D8 |
| `TAILNOVA_KEYSTORE`、`TAILNOVA_KS_PASS` | APK 签名库和密码 |
| `TAILNOVA_RELEASE_BUILD`、`TAILNOVA_APK_CERT_SHA256` | 正式构建开关及固定 APK 签名证书 SHA-256 |
| `TAILNOVA_LLVM_MINGW` | Windows ARM64 LLVM-MinGW 根目录 |
| `TAILNOVA_JOBS`、`GOMAXPROCS` | 原生及 Go 构建并行度 |
| `TAILNOVA_RELEASE_PUBLIC_KEY`、`TAILNOVA_RELEASE_PRIVATE_KEY_FILE` | 正式内置 Ed25519 公钥及发布者本地签名使用的私钥文件 |

开发 APK 默认使用 `android/app/keystore/tailnova.jks`（缺失时生成）；正式 APK 必须显式指定现有签名库、密码及证书摘要。正式核心及安装包签名见[签名密钥与发布门禁](../docs/CORE-UPDATES.md#签名密钥与发布门禁)。密钥、缓存和生成制品不纳入源码。

Windows zlib 下载和缓存复用均校验固定 SHA-256。Linux 双架构应用打包需要相应交叉编译器及开发包；仅构建本机 GUI 不需要另一架构工具链。

## 桌面核心与离线种子

[core-lock.json](../desktop/core-lock.json) 锁定上游模块版本与模块校验和，以及 Wintun 版本和 ZIP SHA-256。核心构建与回归共用精确 overlay、源码注入及缓存键；种子写入 `build/seed-bin/desktop/<缓存键>/<系统>-<架构>`，出包前核验文件及架构。

首次构建或运行原生核心回归前可在线验证并预取固定模块及依赖，再生成需要的种子：

```sh
python tools/desktop/warm_core.py
python tools/desktop/core.py windows amd64
python tools/desktop/core.py linux arm64
```

按实际所需平台与架构选择目标。完整安装包不在用户机器下载核心；种子和更新器缓存是受信构建输出，不使用来源不明的缓存或清单。锁升级见[核心种子](../docs/DEVELOPMENT.md#核心种子)，锁变更不会自动推进公开更新清单。

`python tools/clean_build_cache.py` 仅预览过期桌面核心与更新器缓存；确认无并发构建后才使用 `--move-to <仓库外同卷新目录>`。保留当前缓存、每目标最新一个完整的历史缓存和不完整缓存，不清理发布文件、历史备份、签名库及工具链。

### 验证

```sh
python tests/run.py packaging
python tests/run.py artifacts
python tests/run.py release
```

分别验证隔离打包逻辑、已有全部安装包、已签名的正式候选集。独立核心候选的构建、签名、发布条件及清单见[核心更新与发布](../docs/CORE-UPDATES.md)；专用制品与真机验收见[测试指南](../tests/README.md)。
