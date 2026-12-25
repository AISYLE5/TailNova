# TailNova 测试指南

所有独立测试、平台夹具及验收脚本集中在 `tests/`。默认测试不安装应用、不登录尾网、不修改真实服务、账户、共享目录或桌面设置。测试使用回环连接、合成数据、临时目录及隔离的系统接口。需要真实安装或网络命名空间的验收测试必须显式运行。

## 统一入口

在仓库根目录运行（Linux 可用 `python3`）：

```sh
python tests/run.py --list
python tests/run.py quick
python tests/run.py all
```

| 测试组 | 覆盖范围及前置条件 |
| --- | --- |
| `quick` | Python 打包/缓存/策略夹具、Android 纯 JVM、Go 主机端 bridge/updater。需 Python 3.9+、JDK、Go，不需要 Android SDK 或桌面编译环境。 |
| `android` | JVM 与 Android API 34 SDK 测试、Go bridge；Linux 额外运行模块脚本和原生 Guard 夹具。Windows 明确报告 Linux 专属项跳过。 |
| `android-runtime` | Linux 专属的模块脚本和 Guard 测试，需 C++20 g++；不需要 JDK/SDK。 |
| `desktop` | 本机 Windows 或 Linux 原生构建、协议、UI、共享、隔离安装/服务夹具与 Go updater；Windows 还运行原生 Go bridge 互操作。 |
| `desktop-core` | 锁定 Tailscale 核心的精确 overlay 及隔离 Go 测试（PC IPv4 绕行、Windows Taildrive 账号/会话注册）；需要已缓存的 Go 模块和工具链，不操作实际网络。亦包含在 `desktop` 和 `all`。 |
| `packaging` | Python 离线打包、缓存清理安全性、校验清单、包布局和 Taildrive 教程验证。无需预构建产物。 |
| `artifacts` | 只读检查 `dist/` 当前版本全部七个安装包、ZIP 内容、Android 模块/独立 APK 一致性、实际 ARM64 ELF 和平台/聚合 SHA256 清单；若存在核心候选归档，一并验证它与完整模块。缺少或不匹配即失败，不触发构建。 |
| `all`（默认） | 本机所有安全源码测试组（不含 `artifacts` 和真实设备验收），需要相应 JDK、SDK、Go 与桌面构建依赖。 |

`python tests/run.py desktop --no-build` 使用已有的本机原生测试二进制；`all --no-build` 同理。Go 可通过 `GO` 指定执行文件；Java 可用 `JAVA_HOME`，SDK 用 `ANDROID_SDK_ROOT` 或 `ANDROID_HOME`，也会检查仓库的 API 34 本地平台文件。首次构建或 Go 依赖未缓存时，按项目构建工具要求准备依赖。`packaging` 不需要 Go 或 SDK，并使用小型制品验证流式归档、SHA-256、一致版本和生产/测试 overlay 组合顺序。

任何必需测试失败会立即停止并返回非零退出码。仅明确缺少可选平台能力时允许跳过，例如没有普通用户 systemd 管理器；不能把编译、断言或测试超时当作跳过。顶层默认清除实机验收、交叉构建及禁用断言/筛选测试的环境变量；需要专用验收请直接调用对应脚本或 Go 包，不将这些选项带入日常测试。

## 目录设计

```text
 tests/
 ├─ run.py                    跨平台测试入口
 ├─ android/
 │  ├─ jvm/com/aisyle/tailnova/  纯 Java 测试及 TestSupport
 │  ├─ sdk/com/aisyle/tailnova/  需 android.jar 的测试
 │  ├─ test.py                 Java 编译/运行入口
 │  └─ module.sh, guard.py, install.sh, check_package.py, check_core.py
 ├─ desktop/
 │  ├─ common/               两端 C++ 共享断言、模拟 LocalAPI、传输和数据夹具
 │  ├─ windows/              Windows 原生、安装器及 Shell 测试
 │  ├─ linux/                Linux 原生、GTK、服务切换及共享测试
 │  ├─ taildrive/            公共策略教程及真实上游 WebDAV 夹具
 │  └─ core-bypass/          私有核心绕行与 Taildrive 会话安全测试
 └─ packaging/              发布、校验清单、缓存与核心种子/制品测试
```

Android 应用生产目录不再存放 JVM/SDK 测试代码。Go 的 `*_test.go` 保持在对应 Go 包目录（`tools/android/core/bridge`、`desktop/updater`、其内部包），因为它们需验证包内未导出接口，遵循 `go test` 的原生包级组织方式。跨平台套件会调用这些包，而不复制测试实现。Android 增加初始/最终回执丢失后的原 ID 查询、精确目录保存（包含末尾空格）、暂存文件释放及 ZIP 名称安全回归；Guard 夹具检查按需启动后不遗留多余文件描述符。

桌面 `common/fixture.py` 按固定种子生成中文路径、空目录、高熵内容、隐藏文件和 PNG；原生单元与集成测试结束后，由 Python 独立验证 ZIP 精确入口、内容、CRC 和 STORE/DEFLATE 压缩方式。Windows/Linux 共用测试数据与生产 HTTP 解析器夹具，共用唯一的接收者批次构造并验证排队、取消、容量及独立结果，但仍运行各自真实平台 API 和 UI 控件。失败的桌面原生夹具保留诊断路径，成功后清理本次生成的临时目录。原生测试构建使用独立 CMake 目录（Windows `build/windows-tests-<arch>`、Linux `build/linux-tests`），不覆盖发布 GUI 或使其缓存失效。

## 单独运行

- Android：`python tests/android/test.py jvm`（纯 JVM）或 `python tests/android/test.py sdk`（API 34）；默认 `all`。Linux 的 `sh tests/android/module.sh`、`python3 tests/android/guard.py` 可各自运行。
- Windows：`pwsh -NoProfile -File tests/desktop/windows/test.ps1`；`-SkipBuild` 使用现有二进制，`-FixturesOnly` 只跑安全 PowerShell/Python/Go 夹具。详见 [Windows 专项指南](desktop/windows/README.md)。
- Linux：`bash tests/desktop/linux/test.sh`；`--no-build` 使用 `build/linux-tests` 中的测试二进制。GTK 夹具统一使用私有 Xvfb、D-Bus（包括系统总线地址）、HOME/XDG 和临时数据；GTK Critical 直接视为失败。失败保留夹具；设置 `TAILNOVA_KEEP_FIXTURE=1` 可保留成功现场。不要在真实会话直接运行 GTK 测试二进制；使用 `bash tests/desktop/linux/gtk-fixture.sh <fixture-dir> <1|2> <binary> [args...]`。
- Go：`go -C tools/android/core test -race ./bridge`、`go -C desktop/updater test ./...`。常规主机测试不运行需要实际归档、系统服务或 Android 私有网络命名空间的 opt-in 测试。

## 制品与专用环境验收

下列不属于默认源码测试组，应准备可信的本地产物或专用 VM：

- `python tests/run.py artifacts` 检查当前七件制品；Android 完整包可在 Linux 以 `bash tests/android/install.sh dist/TailNova-<version>-full.zip` 在临时目录模拟安装，不接触真实设备。`python tests/android/check_core.py dist --module dist/TailNova-<version>-full.zip --seed build/seed-bin/tailscaled-arm64` 独立只读复核 Android 核心候选元数据、SHA256、tar 成员安全性、ELF/ABI 与内嵌核心一致性。
- `python tests/desktop/windows/package-arch.py amd64 dist/TailNova-<version>-amd64.exe`（也支持 `arm64`）深入比对已有 NSIS 载荷、GUI、CLI、daemon、Wintun 和种子；不触发编译或安装。Windows Shell/安装器真实 UI 仅在 [专用 Windows 试验机](desktop/windows/README.md) 显式启用。
- `python3 tests/packaging/desktop-core-smoke.py dist/TailNova-<version>-amd64.deb` 静态核对 Debian 包和实际 ELF；`arm64` 包也可静态核对。`--vm-daemon` 另行启动包内同架构 daemon 的私有 userspace socket（无登录或修改网卡），只在专用 Linux VM 使用。
- [Taildrive 专项](desktop/taildrive/README.md) 包含无需联网的上游原生 WebDAV 测试及 WebDAV 地址复制和共享管理回归。
- Android 绕行内核的实际规则验收须在隔离网络命名空间内，设置 `TN_NETNS=1` 并指定私有 `TN_TEST_DIR`；测试复核命名空间。正式发布前仍应使用专用的已登录测试设备完成锁屏/解锁、重启、核心切换、真实文件/文本传输及授权回归。
