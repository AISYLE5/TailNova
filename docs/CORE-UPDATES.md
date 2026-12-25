# 核心更新与发布

[架构](ARCHITECTURE.md) · [开发指南](DEVELOPMENT.md)

本文描述设备更新行为、公开更新清单和发布工作流。本地应用打包与种子维护见[构建](DEVELOPMENT.md#构建)。

## 版本和更新通道

TailNova 应用/模块版本、Tailscale 上游核心版本、桌面核心打包修订独立管理。核心更新不更新 APK、Android 模块、桌面程序、更新器本身或节点认证状态。

| 更新对象 | 公开清单 | 消费方 |
| --- | --- | --- |
| Android 模块 | [android-module-update.json](../feeds/android-module-update.json) | 模块管理器（地址见 [module.prop](../android/module/module.prop)） |
| Android ARM64 核心 | [android-core-update.json](../feeds/android-core-update.json) | 精简模块安装器、设备核心更新器 |
| Windows / Linux 应用 | [desktop-app-update.json](../feeds/desktop-app-update.json) | 桌面应用版本检查器 |
| Windows / Linux 核心 | [desktop-core-update.json](../feeds/desktop-core-update.json) | 本机核心更新器（windows-amd64、windows-arm64、linux-amd64、linux-arm64） |

`feeds/` 存放公开更新清单，`status: unpublished` 表示占位、尚无该通道可下载的公开版本。本次源码中的四份清单均处于该状态；实际发布状态以清单内容为准。[desktop/core-lock.json](../desktop/core-lock.json) 仅锁定桌面构建种子，不代表公开更新通道中的版本。Android 构建以显式上游标签或解析出的稳定标签为输入，不使用桌面锁。

两种核心使用同一个 GitHub Release：固定标签 `core`、Prerelease、非 Latest；资产按版本命名，桌面另含修订。通过 HTTPS 和项目仓库建立信任，哈希校验不等同于独立的离线代码签名。

## Android 核心

### 设备端行为

完整模块内置 ARM64 核心，可离线安装；精简模块从公开核心清单解析版本并在安装时下载、校验核心，通道未发布时应使用完整模块。后续更换核心由[设备更新器](../tools/android/core/bridge/update_android.go)处理，不替换 APK 或模块文件。

系统页「软件」显示模块和核心版本，「检查更新」直接进入检查及满足条件时的安装流程，而非仅查询。Root 终端命令如下：

| 操作 | 命令 |
| --- | --- |
| 查询新版，不替换核心 | `tailscaled.update check` |
| 查询当前、最新、上次检查和备份版本 | `tailscaled.update status` |
| 检查并安装符合条件的新核心 | `tailscaled.update run` |
| 恢复本机保留的上一版 | `tailscaled.update rollback` |

更新器比较上游版本，只安装严格更新且距公开清单 `publishedAtEpoch` 已满 6 小时的版本。查询可在等待期内报告可用新版；并不意味着立即安装。自动更新默认开启，每 24 小时检查一次（配置见[模块配置](DEVELOPMENT.md#模块配置)），仅在模块启用且服务期望运行时调度；网络错误后约 1 小时重试，未发布清单按正常周期检查。手动查询也会读取在线清单，不能当作无网络的本地状态检查。

更新步骤：

1. 读取固定仓库和标签的 HTTPS 清单，校验版本、发布时间及 ARM64 资产名。
2. 下载 `tailscale_<版本>_arm64.tgz` 和同名 `.sha256`，核对 SHA-256。归档仅允许一个普通 `tailscaled` 文件；更新器限制压缩包大小为 64 MiB、解包核心为 128 MiB。
3. 写入 `tailscaled.new`，检查 `--tailnova-info` 返回的 `TailNova-ABI-1` 及准确版本，设置权限和 SELinux 标签。
4. 通过硬链接保存当前核心为 `tailscaled.prev`，再原子重命名替换核心。更新由独立进程执行，运行中的核心交由 [tn-guard](../android/guard/guard.cpp) 刷新并等待新控制套接字；启动失败时尝试恢复备份。手动停机状态不因更新被启动。

互斥锁防止重复安装、回滚及模块替换冲突。回滚只恢复本地上一版文件；网络连通性、DNS 或远端设备是否可达不是更新成功条件，也不会单独触发核心回滚。

### 构建和工作流

[Android 构建脚本](../tools/android/core/build-binaries.sh) 使用目标稳定标签的上游源码、移植补丁及 TN1 桥接，交叉编译 Android ARM64 核心，执行二进制检查，生成：

- `dist/tailscale_<版本>_arm64.tgz`；
- `dist/SHA256SUMS`、`dist/latest.json`（本地候选元数据）；
- `build/seed-bin/tailscaled-arm64`（通过校验后刷新完整模块的种子）。

本地示例（版本仅作示例，非公开通道版本）：

```sh
bash tools/android/core/build-binaries.sh v1.106.7
go -C tools/android/core test -mod=readonly -count=1 ./bridge
python3 tests/android/check_core.py dist --seed build/seed-bin/tailscaled-arm64
```

[android-core-update.yml](../.github/workflows/android-core-update.yml) 每日 16:00 UTC（北京时间次日 00:00）解析上游稳定 Release；定时任务只有版本高于已发布清单或清单明确尚未发布时才构建。手动触发可指定 `tag`，留空解析最新稳定 Release。

构建作业仅需内容读取权限，运行 Go 主机回归、归档夹具、移植构建和核心成品检查，生成 `android-core-candidate`。手动触发的 `publish` 默认 true；仅构建验证时选择 false。发布作业从最新 main 复核候选，更新成功后追加 `tailscale_<版本>_arm64.tgz` 及 `.sha256`、`.LICENSE`、`.json` 三个同名附属资产；最后用 [feed.py](../tools/android/core/feed.py) 在候选元数据上补充 `repo`、`publishedAtEpoch` 并推进公开清单。手动构建可上传旧版本资产，但不会回退清单；相同版本不修改发布时间。故障报告作业独立拥有 Issue 写权限。

## 桌面更新

### 应用版本检查

设置页「TailNova 版本」检查应用清单，[app_check.go](../desktop/updater/app_check.go) 校验 schema、仓库、状态、版本和本机平台。适配本机的新版本存在时，仅在用户确认后打开对应 `v<应用版本>` Release 页面；不下载、提权或执行安装器。网络失败与未发布、无新版分别处理。

正式发布时，先准备 `v<应用版本>` Release 和各平台安装包，再将应用清单写为 schema 1、repo `AISYLE5/TailNova`、status `published`、version（稳定 x.y.z）及 `platforms`（仅列实际已发布的平台键）。Android 模块清单由模块管理器使用。两者均不由核心发布工作流推进。

### 核心更新及恢复

自带核心的离线种子随完整桌面安装包安装。设置页「Tailscale 内核」显示运行中 daemon 返回的版本，无法读取时不以种子冒充运行版本；独立更新器以磁盘中的 `core/seed.json` 比较已安装核心。Windows PATH 上的 `tailnova` 为 CLI/更新器入口，Linux 的 `/usr/bin/tailnova` 脚本分发网络命令、更新和桌面动作。

| 操作 | 命令 |
| --- | --- |
| 检查核心更新（不提权） | `tailnova update --check` |
| 安装核心更新 | Windows 管理员终端：`tailnova update`；Linux：`sudo tailnova update` |
| 恢复中断的更新事务 | Windows 管理员终端：`tailnova update --recover`；Linux：`sudo tailnova update --recover` |
| 查看 CLI 与运行中的 daemon 版本 | `tailnova version --daemon` |

GUI 在确认版本后才请求系统授权，并在授权进程中核对确认的版本与修订，避免自动安装已经改变的候选。CLI 直接安装时需管理员权限。

[桌面核心更新器](../desktop/updater/main.go) 按上游版本、再按数值修订（r1、r2 …）比较防降级；本地构建种子修订为 r0。清单采用 schema 1，包含 repo、status、version、revision 以及按平台键索引的大小和 SHA-256。仅从固定 `core` Release 下载与本机匹配的资产；HTTPS 重定向受允许域名限制。

更新器在受保护安装目录的私有暂存区校验 ZIP 大小、SHA-256、固定成员列表、成员大小和哈希、版本、修订、PE/ELF 架构，然后执行目录切换：

1. 写入 `.core-was-running` 记录服务原状态；仅在服务先前运行时停止自身服务。
2. 将 `core/` 改名为 `.core-previous/`，把已验证的新核心放到 `core/`。
3. 仅恢复先前运行的服务，并通过私有 LocalAPI 核对确切的 daemon 版本；启动或版本检查失败时尝试恢复旧核心及原服务状态。
4. 成功后先移出备份目录，再删除事务标记和旧文件。不会长期保留可任意降级的备份。中断后使用 `--recover` 处理事务标记及本地备份。

若官方 Tailscale 冲突保护或核心正常停机导致自带服务预期停止，允许已验证新文件保持安装，不以此为由重启旧核心。原先停止的服务保持停止；处理冲突后用户手动启动服务。这里的启动校验仅检查本机 daemon，不验证 Tailnet 连通性。

Windows 的 [安装事务](../desktop/windows/install-transaction.ps1) 与核心更新共用独占文件锁；完整安装包先解包、验证，再记录旧文件及服务状态并切换。安装中断后重新运行安装包处理其事务；若提示独立核心事务未完成，则先使用 `tailnova update --recover`。Linux 更新器与 apt/dpkg 使用同一后端锁文件上的 POSIX 记录锁互斥，[软件包脚本](../desktop/linux/package-prepare) 拒绝覆盖未完成的核心事务。不要删除锁文件或手工清理事务标记。完整应用安装包始终部署该包所带种子，独立更新后仍可覆盖安装，也可再次检查核心更新。

### 桌面候选包和工作流

[desktop-core-update.yml](../.github/workflows/desktop-core-update.yml) 支持三类触发：

- 定时（每日 16:00 UTC）：检查上游稳定 Release，候选必须不低于构建锁、且比公开清单更新；
- 正式应用 Release 发布（排除 prerelease 和 `core`）：按构建锁版本、修订 r1 判断是否需要核心候选；
- 手动：指定 version（留空使用构建锁）、revision（默认 1）及 publish（默认 true；只验证时设 false）。

准备作业只解析一次版本和锁，执行共享打包及更新器测试。四平台矩阵使用同一锁编译核心和生成 ZIP；原生 Windows ARM64 对真实候选包执行更新事务测试及 CLI/daemon 冒烟；汇总作业校验四平台资产、构建清单，并在 Linux AMD64 执行更新事务测试。所有步骤成功才上传 `desktop-core-release-candidate` 供发布作业消费。工作流不修改仓库中已提交的构建锁。

本地等效资产构建（使用 [构建锁](../desktop/core-lock.json) 的版本；下列 1.106.6 为当前锁的示例，修改锁后同步替换命令中的版本）：

```sh
python tools/desktop/release.py build windows amd64 1 dist/core-v1.106.6-r1
python tools/desktop/release.py build windows arm64 1 dist/core-v1.106.6-r1
python tools/desktop/release.py build linux amd64 1 dist/core-v1.106.6-r1
python tools/desktop/release.py build linux arm64 1 dist/core-v1.106.6-r1
python tools/desktop/release.py feed 1.106.6 1 dist/core-v1.106.6-r1
```

[release.py](../tools/desktop/release.py) 输出四个 `tailnova-core-<系统>-<架构>-v<版本>-r<修订>.zip` 和候选 `desktop-core-update.json`。发布作业将后者复制为 `desktop-core-v<版本>-r<修订>.json`，随 ZIP 一同上传；同一上游版本改变补丁或资产内容时须增加修订。

## 公开发布的一致性

两工作流的发布作业使用共同并发组 `tailnova-core-publication`，且只有发布作业拥有内容写权限。[core_release.py](../tools/core_release.py) 初次创建非 Latest 的预发行草稿，读取并核对远端资产，上传缺失的版本化资产，确认 GitHub 返回的大小、SHA-256 和 uploaded 状态后公开草稿。已存在同名资产必须完全匹配，绝不覆盖；固定 Release 必须允许追加，不可变 Release 将导致发布失败。

资产验证完成后，从最新 main 复核并推进对应公开清单。分支在此期间被推进时，最多尝试三次，均从新 main 重查，不强制推送、不降低版本（桌面含修订）。桌面旧版或相同版本/修订不进入发布。两条工作流不删除历史资产、不替换应用安装包，也不会在核心发布失败时推进清单。

## 更新验证

- Android：Go 主机测试、[候选包检查](../tests/android/check_core.py)，专用设备上核对 `tailscaled.update check`、`tailscaled.update status`、实际更新和回滚。双栈 DNS、SSH 身份与真实网络恢复须另行验收。
- 桌面：`go -C desktop/updater test -mod=readonly -count=1 ./...` 验证 feed、版本顺序、归档、服务状态、更新及恢复；测试环境变量 `TAILNOVA_TEST_ARCHIVE` 指向本机架构的真实候选 ZIP 可运行额外更新事务检查。Linux 需将候选四平台清单放在 ZIP 同目录，测试在临时状态目录及私有 userspace socket 启动 daemon，不使用实际登录状态。
- 安全源码回归与专用设备验收的区别、其余测试入口见[运行测试](DEVELOPMENT.md#运行测试)。
