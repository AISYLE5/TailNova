# TailNova 测试指南

默认测试使用临时目录、合成数据、回环连接及隔离的系统接口，不安装应用、不登录 Tailnet、不更改真实服务、账号、网卡或共享目录。制品及真机验收另行执行。

## 统一入口

在仓库根目录运行（Linux 可用 python3）：

```sh
python tests/run.py --list
python tests/run.py quick
python tests/run.py all
```

| 测试组 | 主要覆盖 | 依赖或限制 |
| --- | --- | --- |
| quick | 打包/签名夹具、Android JVM、Go bridge/updater | 不需要 Android SDK 或原生桌面构建 |
| android | JVM/SDK、Go bridge；Linux 另测 route、模块、Guard 和中继 | SDK API 34 |
| android-runtime | 模块脚本、Guard 与中继 | 仅 Linux，不需要 JDK/SDK |
| desktop | 本机原生界面、传输、Taildrive、安装夹具、更新器及私有核心 | Windows/Linux 本机工具链 |
| desktop-core | 固定上游 overlay、路由策略、会话与收件授权、核心冲突、私有 CLI | 预取锁定 Go 模块及依赖 |
| packaging | 版本/架构、签名、哈希、归档、缓存、发布策略和包布局 | Python；完整密码学回归需 OpenSSL |
| artifacts | 已有七件安装包、校验清单及可选 Android 核心候选 | 只读校验，不重新构建 |
| release | 正式 APK 签名身份、安装包签名清单、四份候选清单及五个核心包 | 已签名的本地发布候选 |
| all | 当前宿主的默认源码回归 | 不包含制品和实际安装验收 |

`desktop --no-build` 或 `all --no-build` 使用已有原生桌面测试二进制；私有核心测试仍会编译其独立 Go 夹具和 CLI。首次运行桌面核心回归前，用 `python tools/desktop/warm_core.py` 在线验证并预取固定 Go 模块及依赖。

Go 可通过 `GO` 或 PATH 指定，JVM 测试使用 JDK 11+（`JAVA_HOME` 或 PATH），Android SDK 测试需要 API 34 的 android.jar。Windows 原生测试需要 PowerShell 7；Linux GTK 测试需要 Xvfb、D-Bus 及本机原生依赖。

默认入口清除实机验收、交叉编译及 Go 测试过滤等环境变量。必需断言或构建失败必须导致测试失败；平台或工具条件导致的显式跳过不代表对应能力已经验证。[native-regression](../.github/workflows/native-ci.yml) 覆盖 Android、Windows amd64/arm64 和 Linux amd64/arm64。

## 测试组织

Go 单元测试随生产 Go 包保存；Java、C++、脚本和专项夹具位于 `tests/`。两端共享确定性测试数据和实际协议实现，分别验证原生系统接口。

- 会话变更、过期配置拒绝、独立文件/文本能力。
- 绕行规则规范化、受保护策略、接口变化及应用/撤销。
- 原生传输、取消、错误处理、稳定收件项 ID、同名与中断恢复及 ZIP 内容。
- 原生账户、发送选择、网络设置、共享及关键窗口交互。
- 安装事务、归档验证、签名防篡改、制品与架构一致性。

## 单独运行

```sh
python tests/android/test.py jvm
python tests/android/test.py sdk
go -C tools/android/core test -mod=readonly -count=1 ./bridge
go -C desktop/updater test -mod=readonly -count=1 ./...
```

Linux 还可单独运行 `go -C tools/android/core test -mod=readonly -count=1 ./route`、`sh tests/android/module.sh`、`python3 tests/android/guard.py`。

| 平台 | 入口 |
| --- | --- |
| Windows | `pwsh -NoProfile -File tests/desktop/windows/test.ps1`，支持 -SkipBuild、-FixturesOnly；见 [Windows 说明](desktop/windows/README.md) |
| Linux | `bash tests/desktop/linux/test.sh`，支持 --no-build；GTK 由 [gtk-fixture.sh](desktop/linux/gtk-fixture.sh) 启动独立显示、D-Bus、HOME/XDG 环境，不直接在真实桌面运行测试 |
| 制品 | 见[打包测试](packaging/README.md) |

失败的原生夹具保留供诊断，不应手工更改系统目录权限或真实服务来使隔离回归通过。

## 制品与真机验收（非默认）

`python tests/run.py artifacts` 核对已有安装包，`python tests/run.py release` 复验[已签名的本地候选集](../docs/CORE-UPDATES.md#首次安装制品的独立签名)，均不触发实际安装或发布。

Linux 可在临时文件树中模拟模块安装（示例版本按实际制品替换）：

```sh
bash tests/android/install.sh dist/TailNova-1.0.0-full.zip
bash tests/android/install.sh dist/TailNova-1.0.0.zip dist/core dist/feeds/android-core-update.json
```

精简模块使用实际签名清单及同源校验器，并与 `TS_ANDROID_CORE` 指定的核心种子比较，默认种子为 `build/seed-bin/tailscaled-arm64`。

- **Android：** 在专用 Root 设备核对不同系统版本、Wi-Fi/移动数据、锁屏、进出后台、重启、收件目录及可移动存储。真实内核策略测试需要隔离网络命名空间和对应显式测试开关。
- **Windows/Linux：** 在专用设备或 VM 验收系统服务冲突、桌面会话、真实策略路由、防火墙、文件、剪贴板、Taildrive，以及真实安装、升级和卸载。
- **视觉与交互：** 人工核对中英文、浅深色、窄宽窗、高 DPI、长路径、错误提示和键盘焦点，无需维护截图矩阵。

真实设备验收与日常隔离回归不可互相替代。
