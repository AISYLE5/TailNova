# 核心更新与发布

[架构](ARCHITECTURE.md) · [开发指南](DEVELOPMENT.md)

本文描述设备更新行为、公开更新清单和发布工作流。本地应用打包与种子维护见[构建](DEVELOPMENT.md#构建)。

## 版本和更新通道

TailNova 应用/模块版本、Tailscale 上游核心版本、三端核心打包修订独立管理。核心更新不更新 APK、Android 模块、桌面程序、更新器本身或节点认证状态。

| 更新对象 | 公开清单 | 消费方 |
| --- | --- | --- |
| Android 模块 | [android-module-update.json](../feeds/android-module-update.json) | 模块管理器（地址见 [module.prop](../android/module/module.prop)） |
| Android ARM64 核心 | [android-core-update.json](../feeds/android-core-update.json) | 精简模块安装器、设备核心更新器 |
| Windows / Linux 应用 | [desktop-app-update.json](../feeds/desktop-app-update.json) | 桌面应用版本检查器 |
| Windows / Linux 核心 | [desktop-core-update.json](../feeds/desktop-core-update.json) | 本机核心更新器（windows-amd64、windows-arm64、linux-amd64、linux-arm64） |

`feeds/` 存放公开更新清单，`status: unpublished` 表示占位、尚无该通道可下载的公开版本。测试环境优先离线构建并安装配套版本；实际发布状态以清单内容为准。各核心只接受当前 ABI/协议且具有有效签名的更新。[desktop/core-lock.json](../desktop/core-lock.json) 指定三端默认构建的上游版本。Android 构建可显式指定上游标签，公开更新通道仍独立管理。

两种核心使用同一个 GitHub Release：固定标签 `core`、Prerelease、非 Latest；Android 通过 ABI 1 资产名及核心标识约束兼容性；桌面清单显式声明 protocol=1。两端使用 HTTPS、固定仓库、Ed25519 清单签名、SHA-256 和归档校验，客户端内置受信公钥。

## Android 核心

### 设备端行为

完整模块内置 ARM64 核心，可离线安装；精简模块从公开核心清单解析版本并在安装时下载、校验核心，通道未发布时应使用完整模块。安装器预先验证全部组件，锁定新旧更新器 inode，持久化安装事务后才切换目录；未完成的事务在下次安装恢复，在恢复完成前 guard 与 boot 拒绝启动混合代次。后续更换核心由[设备更新器](../tools/android/core/bridge/update_android.go)处理，不替换 APK 或模块文件。

系统页「软件」显示模块及核心版本。Root 终端可用以下命令：

| 操作 | 命令 |
| --- | --- |
| 查询新版，不替换核心 | `tailscaled.update check` |
| 查询当前、最新、上次检查和备份版本 | `tailscaled.update status` |
| 检查并安装符合条件的新核心 | `tailscaled.update run` |
| 恢复本机保留的上一版 | `tailscaled.update rollback` |

系统页「检查更新」先调用 `update-check` 获取清单。后端返回 `available`、`installable` 和最早安装时间 `installAfter`（Unix 秒），状态页从本地清单按同一规则计算。等待期内显示目标版本和本地时间。可安装时，确认框列出当前版本、目标版本及重启影响。用户确认后才发送 `update <版本>-r<修订>`，清单版本变化时重新确认。后台调度独立运行。

更新器先比较上游版本、再比较打包修订，只安装严格更新且公开清单 `publishedAtEpoch` 已满 6 小时的版本。等待期内查询可报告新版。自动更新默认开启，每 24 小时检查一次（配置见[模块配置](DEVELOPMENT.md#模块配置)），仅在模块启用且服务期望运行时调度；网络错误后约 1 小时重试，未发布清单按正常周期检查。手动查询也会读取在线清单，不能当作无网络的本地状态检查。

更新步骤：

1. 读取固定仓库的 HTTPS 清单，验证 Ed25519 签名、版本、修订、发布时间及与 ABI 1 匹配的 ARM64 资产名。
2. 下载 `tailscale_<版本>_abi1_r<修订>_arm64.tgz` 和同名 `.sha256`，核对 SHA-256。归档仅允许一个普通 `tailscaled` 文件；更新器限制压缩包大小为 64 MiB、解包核心为 128 MiB。
3. 写入 `tailscaled.new`，检查 `--tailnova-info` 返回的 `TailNova-ABI-1` 及准确版本与修订，设置权限和 SELinux 标签。
4. 通过硬链接保存当前核心为 `tailscaled.prev`，再原子重命名替换核心。更新由独立进程执行，运行中的核心交由 [tn-guard](../android/guard/guard.cpp) 刷新并等待新控制套接字；启动失败时尝试恢复备份。手动停机状态不因更新被启动。

互斥锁防止重复安装、回滚及模块替换冲突。回滚只恢复本地上一版文件；网络连通性、DNS 或远端设备是否可达不是更新成功条件，也不会单独触发核心回滚。

### 构建核心候选

[build-binaries.sh](../tools/android/core/build-binaries.sh) 从校验和数据库验证的上游 Go 模块构建，应用 Android 移植补丁与 TN1 桥接，校验 ARM64 二进制后输出：

- `dist/tailscale_<版本>_abi1_r<修订>_arm64.tgz`；
- `dist/SHA256SUMS`、`dist/latest.json`（候选元数据）；
- `build/seed-bin/tailscaled-arm64`（完整模块种子）。

在 Linux/WSL 中执行，下列版本与修订仅作示例；不传版本时读取构建锁，脚本自身默认修订为 1，正式工作流显式传入修订（默认 2）。

```sh
bash tools/android/core/build-binaries.sh v1.106.7 2
go -C tools/android/core test -mod=readonly -count=1 ./bridge
python3 tests/android/check_core.py dist --seed build/seed-bin/tailscaled-arm64
```

构建与公开发布互相独立。修订、签名及 CI 门禁见[核心发布工作流](#核心发布工作流)。

## 桌面更新

### 应用版本检查

设置页「TailNova 版本」检查应用清单，[app_check.go](../desktop/updater/app_check.go) 校验 schema、仓库、状态、版本和本机平台。适配本机的新版本存在时，仅在用户确认后打开对应 `v<应用版本>` Release 页面；不下载、提权或执行安装器。网络失败与未发布、无新版分别处理。

应用清单由[应用发布工作流](#手动构建和发布应用)在核验对应稳定 Release 后推进，不由核心工作流修改。

### 核心更新及恢复

自带核心的离线种子随完整桌面安装包安装。设置页「Tailscale 内核」显示运行中 daemon 返回的版本，无法读取时不以种子冒充运行版本；独立更新器以磁盘中的 `core/seed.json` 比较已安装核心。Windows PATH 上的 `tailnova` 为 CLI/更新器入口，Linux 的 `/usr/bin/tailnova` 脚本分发网络命令、更新和桌面动作。

| 操作 | 命令 |
| --- | --- |
| 检查核心更新（不提权） | `tailnova update --check` |
| 安装核心更新 | Windows 管理员终端：`tailnova update`；Linux：`sudo tailnova update` |
| 恢复中断的更新事务 | Windows 管理员终端：`tailnova update --recover`；Linux：`sudo tailnova update --recover` |
| 查看 CLI 与运行中的 daemon 版本 | `tailnova version --daemon` |

GUI 在确认版本后才请求系统授权，并在授权进程中核对确认的版本与修订，避免自动安装已经改变的候选。CLI 直接安装时需管理员权限。

[桌面核心更新器](../desktop/updater/main.go) 按上游版本、再按数值修订比较防降级；清单及种子必须声明 protocol=1，种子修订读取[各平台修订](../tools/core-revisions.json)的 desktop 字段。清单采用 schema 1，包含 repo、status、protocol、version、revision、签名以及按平台键索引的大小和 SHA-256。仅从固定 `core` Release 下载与本机匹配的资产；HTTPS 重定向受允许域名限制。

更新器在受保护安装目录的私有暂存区校验 ZIP 大小、SHA-256、固定成员列表、成员大小和哈希、版本、修订、PE/ELF 架构，Linux 暂存区校验后明确设置可执行文件 0755、元数据 0644 及公共核心目录 0755。随后执行目录切换：

1. 写入 `.core-was-running` 记录服务原状态；仅在服务先前运行时停止自身服务。
2. 将 `core/` 改名为 `.core-previous/`，把已验证的新核心放到 `core/`。
3. 仅恢复先前运行的服务，并通过私有 LocalAPI 核对确切的 daemon 版本；启动或版本检查失败时尝试恢复旧核心及原服务状态。
4. 成功后先移出备份目录，再删除事务标记和旧文件。不会长期保留可任意降级的备份。中断后使用 `--recover` 处理事务标记及本地备份。

若官方 Tailscale 冲突保护或核心正常停机导致自带服务预期停止，允许已验证新文件保持安装，不以此为由重启旧核心。原先停止的服务保持停止；处理冲突后用户手动启动服务。这里的启动校验仅检查本机 daemon，不验证 Tailnet 连通性。

Windows [安装事务](../desktop/windows/install-transaction.ps1) 与核心更新共用独占文件锁；安装中断后重新运行安装包恢复，独立核心事务未完成时先执行 `tailnova update --recover`。Linux [软件包脚本](../desktop/linux/package-prepare) 与更新器使用同一后端锁文件的 POSIX 记录锁，拒绝覆盖未完成事务；不要手工删除锁或事务标记。完整安装包部署其自带种子，安装后仍可检查独立核心更新。

### 桌面核心候选

[release.py](../tools/desktop/release.py) 根据构建锁及修订生成四个 `tailnova-core-<系统>-<架构>-v<版本>-r<修订>.zip` 和候选 `desktop-core-update.json`。对应目标可以在支持其工具链的宿主构建；下例的版本必须与实际构建锁一致。

```sh
python tools/desktop/release.py build windows amd64 2 dist/core-v1.106.7-r2
python tools/desktop/release.py build windows arm64 2 dist/core-v1.106.7-r2
python tools/desktop/release.py build linux amd64 2 dist/core-v1.106.7-r2
python tools/desktop/release.py build linux arm64 2 dist/core-v1.106.7-r2
python tools/desktop/release.py feed 1.106.7 2 dist/core-v1.106.7-r2
```

## 核心发布工作流

[core-update.yml](../.github/workflows/core-update.yml) 的触发条件如下：

| 触发 | 构建条件 |
| --- | --- |
| 定时（每日 16:00 UTC，北京时间次日 00:00） | 一次解析上游最新稳定版本；Android 和桌面分别判断清单是否未发布或候选更新，桌面候选不得低于构建锁 |
| 正式应用 Release 发布 | 排除 prerelease 和 `core`；仅桌面端按构建锁与 `CORE_REVISION` 判断，标签上下文不直接发布 |
| 手动 | `platform=both/android/desktop`（默认 both），`version` 可带 v 前缀，留空时 desktop 用构建锁，其余用最新稳定版；`revision` 留空时分别读取[平台修订](../tools/core-revisions.json)，`publish` 默认 false |

- Android 作业执行 Go 回归、归档夹具、移植构建与制品检查，上传 `android-core-candidate`。
- 桌面准备作业解析同一锁和修订，运行打包及 updater 测试；Linux runner 交叉构建四平台核心，Windows ARM64 与 Linux AMD64 执行真实候选归档的更新事务测试，验齐四平台成员和结构后上传 `desktop-core-release-candidate`。工作流不提交修改后的构建锁。
- 有候选时执行原生回归；在 main、回归通过且允许发布时才进入 `core-release` 环境。Android 作业从候选生成同名 `.sha256`、`.LICENSE` 和未签名候选 `.json` 附属资产；[feed.py](../tools/android/core/feed.py) 对公开清单补充仓库、发布时间，再由 core_sign.py 签名。桌面汇总清单签名后作为 `desktop-core-v<版本>-r<修订>.json` 随四个 ZIP 发布。
- Android 发布故障报告作业具有独立 Issue 写权限；新建 Android 构建失败 Issue 需要仓库已存在 `port-failure` 标签。

## 公开发布的一致性

定时任务只解析一次上游版本，Android 和桌面端分别判断是否需要构建。手动触发默认选择 `both`。核心与应用发布共用并发组 `tailnova-core-publication`；核心工作流仅发布作业拥有内容写权限。[core_release.py](../tools/core_release.py) 初次创建非 Latest 的预发行草稿，读取并核对远端资产，上传缺失的版本化资产，确认 GitHub 返回的大小、SHA-256 和 uploaded 状态后公开草稿。Android 归档固定 tar/gzip 元数据。已存在同名已上传资产必须完全匹配，绝不覆盖；仅对重新查询确认仍为 0 字节且无摘要的 `starter` 上传占位执行清理，并重试缺失资产。固定 Release 必须允许追加，不可变 Release 将导致发布失败。

发布作业从最新 main 复核各端已验证的资产，将有更新的清单合并为一次提交。单端构建或资产发布失败时，另一端仍可独立更新。没有清单变化时不提交。分支在此期间被推进时，最多尝试三次，均从新 main 重查，不强制推送、不降低版本（桌面含修订）。相同或更旧的候选不推进清单、不变更发布时间；同上游版本修改包装或补丁时增加修订。工作流保留历史资产。

## 更新验证

- Android：Go 主机测试、[候选包检查](../tests/android/check_core.py)，专用设备上核对 `tailscaled.update check`、`tailscaled.update status`、实际更新和回滚。双栈 DNS、SSH 身份与真实网络恢复须另行验收。
- 桌面：`go -C desktop/updater test -mod=readonly -count=1 ./...` 验证 feed、版本顺序、归档、服务状态、更新及恢复；测试环境变量 `TAILNOVA_TEST_ARCHIVE` 指向本机架构的真实候选 ZIP 可运行额外更新事务检查。Linux 需将候选四平台清单放在 ZIP 同目录，测试在临时状态目录及私有 userspace socket 启动 daemon，不使用实际登录状态。
- 安全源码回归与专用设备验收的区别、其余测试入口见[运行测试](DEVELOPMENT.md#运行测试)。

## 签名密钥与发布门禁

- [正式签名身份](../tools/release-identity.json) 仅保存 Ed25519 公钥和 APK 签名证书 SHA-256。Actions 从同一提交读取公钥，发布作业在 `core-release` 环境中核对 `TAILNOVA_RELEASE_PRIVATE_KEY`。本地正式构建设置 `TAILNOVA_RELEASE_BUILD=1` 和匹配的 `TAILNOVA_RELEASE_PUBLIC_KEY`。开发包缺少公钥时无法使用在线核心更新，也不能用于精简模块安装。
- 发布环境 secret `TAILNOVA_RELEASE_PRIVATE_KEY`：用户独立保管的 Ed25519 PKCS#8 PEM 私钥，严禁入库或嵌入客户端。CI 仅在发布作业中写临时文件并在签名后清理。
- 本地签名工具 `python tools/core_sign.py desktop|android PATH` 读取 `TAILNOVA_RELEASE_PRIVATE_KEY_FILE` 和受信公钥。先完成候选验证再签名，不能替换同名发布内容。
- 发布 APK 还需固定的 `TAILNOVA_KEYSTORE`、`TAILNOVA_KS_PASS` 和 `TAILNOVA_APK_CERT_SHA256`。
- [native-ci.yml](../.github/workflows/native-ci.yml) 处理 push/PR 原生及核心回归；高权限核心发布只能在 main 并通过实际回归门禁后进行。

### 手动构建和发布应用

[app-release.yml](../.github/workflows/app-release.yml) 的构建和发布仅在 `AISYLE5/TailNova` 的 main 手动触发时运行；应用版本和 Android versionCode 取自 `android/module/module.prop`。

默认 `publish=false`：原生回归及桌面构建通过后，在 `app-release` 环境使用正式证书签署 APK，并以 Ed25519 签署七件安装包的总清单；验证实际安装包、候选核心及签名，离线模拟完整/精简模块安装。产物 `signed-app-<提交 SHA>` 保留 14 天，不发布、不修改公开清单。Windows 和 Linux 使用总清单验签，不生成 Authenticode 或 APT 仓库签名。

首次使用需在仓库 Settings → Environments 配置：

| 环境 | Secret | 内容 |
| --- | --- | --- |
| `app-release` | `TAILNOVA_KEYSTORE_BASE64` | 正式 APK 签名库的 Base64，别名 tailnova |
| `app-release` | `TAILNOVA_KS_PASS` | 签名库与别名密码 |
| `app-release` | `TAILNOVA_RELEASE_PRIVATE_KEY` | 匹配正式公钥的 Ed25519 PKCS#8 PEM，保留首尾行及换行 |
| `app-publish` | 无 | 仅 `publish=true` 时使用作业的 `GITHUB_TOKEN` |

签名和发布环境均应限制 main；正式发布设置受信审查人。环境 secret 不会自动共享；仓库及分支规则须允许对应内容写权限和正常快进提交。

正式发布前：

1. 使用核心工作流发布与应用候选一致的核心；核验两份在线核心清单及五个资产。
2. 确认应用 version 和 Android versionCode 已递增，从 main 运行 `publish=true`；本次运行会重新构建、签名并提供候选验收。
3. 通过独立 `app-publish` 环境门禁后，[app_publish.py](../tools/app_publish.py) 再次校验签名、在线核心及 main 提交，向 `v<版本>` 草稿上传七个安装包、总 SHA-256 文件和签名清单。
4. 核对九件资产远端大小及摘要后公开正式 Release，再次核验，仅推进 Android 模块与桌面应用两份清单。

构建前运行 `python tools/release.py preflight` 检查本地清单。正式发布加 `--publishing`，要求两份核心清单均已发布且与构建锁和各自修订一致。若线上核心领先，先复核上游并同步版本锁与平台修订。发布前仍会在线核对实际资产。

若公开成功但清单推送失败，确认 main 仍指向原提交后，仅重跑原工作流失败的发布作业，复用原签名制品。发布工具会复核标签提交、正式版状态和全部九件资产的名称、大小、摘要，匹配后只推进应用清单。同名草稿、资产不一致或 main 前移时停止，需人工复核。不要重新上传或覆盖已有资产。

### 首次安装制品的独立签名

本地首次发布须准备七件安装包及聚合 SHA-256 清单、Android 核心候选目录（`latest.json`、`SHA256SUMS`、`LICENSE`、ABI 1 TGZ）和与构建锁及 `CORE_REVISION` 匹配的四个桌面核心 ZIP。配置正式签名变量后运行（目录按实际位置替换）：

```sh
python tools/release.py prepare ./android-core ./desktop-core
python tests/run.py release
```

准备工具在 `dist/core/` 汇集核心资产，`dist/feeds/` 生成四份候选清单，并签署安装包清单；不修改公开清单或上传 Release。离线复验需要公钥、OpenSSL、Android 构建工具及本机解包工具。任一制品重新构建后重新签名、复验；Android 发布时间参与签名，应在实际发布时生成。

先发布核心，再通过已配置 HTTPS 代理的 GitHub CLI 运行 `python tools/release.py check --online`，只读核对 main 的核心清单及五个对应远端核心资产。未发布时不可分发精简模块。模块管理器通过应用更新清单默认获取完整包。

在线核心签名不能保护初次获得的安装包。发布者亦可在独立受信环境使用 [install_manifest.py](../tools/install_manifest.py) 签署本地七件安装包（示例应用版本 1.0.0）：

```sh
python tools/install_manifest.py sign dist 1.0.0
# 公钥来自独立受信渠道；替换变量为实际 64 位十六进制公钥。
python tools/install_manifest.py verify dist/TailNova-1.0.0-installers.json --public-key "$PUBLIC_KEY" dist/TailNova-1.0.0-full.zip
```

公开签名清单和安装包；不能将同一下载服务器提供的公钥作为唯一信任来源。密钥轮换须通过此前可信渠道发布新的完整安装包。平台原生签名可作额外验证。
