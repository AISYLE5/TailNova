# 核心更新与发布

TailNova 的 Android 和桌面端各有独立的 Tailscale 核心更新通道。**检查核心更新不会更新 TailNova 应用或 Android 模块。** 两端的命令、清单和发布方式不同，不要混用。

| 平台 | 核心更新清单 | 发布方式 |
| --- | --- | --- |
| Android ARM64 | [tailscaled-update.json](../feeds/tailscaled-update.json) | 发布 Android 核心预发行版，再更新 `main` 上的清单 |
| Windows x64/ARM64、Linux amd64/arm64 | [desktop-core-update.json](../feeds/desktop-core-update.json) | 工作流只生成四平台候选包；正式发布需维护者另行完成 |

## Android

### 在设备上检查、更新或回滚

在 TailNova 的 **系统 → 软件** 可以分别看到模块和 `tailscaled` 的版本。点 **检查更新** 会执行更新流程：如果有符合条件的新版，可能直接安装，并非只读查询。只想检查时，在有 Root 权限的终端运行 `tailscaled.update check`。

| 操作 | 命令 |
| --- | --- |
| 查询是否有新版，不安装 | `tailscaled.update check` |
| 查询当前、最新、备份版本及上次检查时间 | `tailscaled.update status` |
| 检查并安装符合条件的新版核心 | `tailscaled.update run` |
| 恢复本机保留的上一版核心 | `tailscaled.update rollback` |

Android 更新器只接受比当前版本新的核心，并等待清单中的发布时间满 **6 小时**才替换文件。因此，检查时显示有新版，不代表现在就会安装。设备端自动更新默认开启，正常检查间隔为 24 小时；仅在模块启用、服务应运行时调度。这个周期和仓库工作流检查上游的时间无关。

更新器下载匹配版本的 ARM64 压缩包，核对 `SHA256SUMS`，再验证程序报告的 TailNova ABI 和版本。替换前保留当前核心；如果运行中的服务更新后未通过健康检查，会尝试恢复旧版。也可以在 **系统 → 软件 → 回滚至上一版本** 手动确认恢复；没有备份时无法回滚。实现见[设备端更新器](../tools/android/core/bridge/update_android.go)和[监督进程](../android/guard/guard.cpp)。

**核心更新与模块更新是两回事。** 首次安装时，精简模块通过核心清单在线下载；完整模块内置核心，可离线安装。之后更换 `tailscaled` 不会替换 APK 或模块。模块管理器读取的是 [`module.prop`](../android/module/module.prop) 指向的[模块更新清单](../feeds/module-update.json)，不是核心清单。

### 构建与发布

[Android 核心工作流](../.github/workflows/android-core-update.yml)每天 06:17 UTC 检查上游，定时任务只为比已发布清单更新的版本构建。推送 `v<版本>-android` 标签或手动触发也可构建；手动触发时 `publish` 默认是 `true`，**只验证构建时应选 `false`**。例如，在仓库根目录运行 `bash tools/android/core/build-binaries.sh v1.106.7` 可为指定的上游标签构建 Android 核心。这个脚本自身不公开发布。

发布时先创建标签为 `v<版本>-android` 的 GitHub **预发行版**（不设为 Latest），上传 `tailscale_<版本>_arm64.tgz`、`SHA256SUMS`、`latest.json` 和 `LICENSE`。成功后才将 `latest.json` 补上 `repo` 和 `publishedAtEpoch`，写入 `main` 分支的 `feeds/tailscaled-update.json`。`status: unpublished` 表示该清单未发布，不应把它当成可下载版本。

### 验证 Android 更新包

在发布前，用 `go -C tools/android/core test ./bridge` 运行主机端的清单、归档等回归测试；在设备上用 `tailscaled.update check` 检查公开通道，用 `tailscaled.update status` 核对备份和版本。两条设备命令都会访问发布清单，不安装核心。

## Windows 和 Linux

Windows x64/ARM64、Linux amd64/arm64 使用 TailNova 自己的更新通道。通道只更新内置 Tailscale CLI、守护进程、许可与平台配套文件（Windows 含 Wintun），不更新桌面程序、服务配置、官方客户端或账号状态。TailNova 始终使用自带内核，官方客户端及其服务由用户独立管理。安装包仍带离线种子。首次安装即可使用独立更新器。

### 核心和桌面应用是两条通道

打开主窗口「设置」页，在账号和开机自启动配置下方分别显示 **TailNova 版本** 与 **Tailscale 内核**。前者显示当前应用版本，后者显示本机内置服务报告的版本；无法读取时不会拿安装种子冒充当前版本。

**TailNova 版本 → 检查更新** 只读取 `feeds/desktop-app-update.json`，不提权或安装任何软件。正式应用发布前保持 `status: unpublished`。正式发布时，先准备标签 `v<版本>` 和对应平台的安装包，再把应用清单置为 `{"schema":1,"repo":"AISYLE5/TailNova","status":"published","version":"1.2.0","platforms":["windows-amd64","windows-arm64","linux-amd64"]}`（示例）。客户端发现适配平台的新版本时可由用户打开发布页。网络错误不会显示为“已是最新”。

### 在设备上检查、更新或恢复

在主窗口点 **Tailscale 内核 → 检查更新**。有新版本时先显示版本差异，确认后才请求系统授权。网络服务若正在运行会短暂中断，已停止的服务保持停止。若官方 Tailscale 正在活动或更新期间启动，TailNova 不与其争用网络；这种预期的自带服务停止不触发旧核回滚重启，用户手动停止官方服务后可重新启动 TailNova。

- 检查：`tailnova update --check`，不需要提权。
- 安装：Linux 用 `sudo tailnova update`；Windows 在管理员终端运行 `tailnova update`。
- 独立内核更新若因断电或退出中断：以管理员身份运行 `tailnova update --recover`。
- Linux 上 `apt` / `dpkg` 与独立内核更新互斥。提示忙时，等正在运行的操作完成后重试，不要删除系统锁文件；若安装或卸载脚本提示有未完成的内核事务，请先用 `sudo tailnova update --recover` 恢复。
- Windows 安装程序先完整解包，再切换文件并按安全策略处理自带服务。正常安装过程仅展示应用安装进度和完成，不显示服务状态；进入应用后才显示连接与恢复提示。若安装程序异常退出，请重新运行安装包；它会处理上次未完成的安装。此时不要用独立内核更新代替修复安装。
- 核对生效版本：`tailnova version --daemon`。桌面软件版本、上游内核版本、同一内核的 TailNova 打包修订（r1、r2 …）彼此独立。
- 完整应用安装包覆盖安装仍按该包所带版本部署；覆盖后可再次检查内核更新。

客户端通过 HTTPS 读取项目 main 分支的 `feeds/desktop-core-update.json`，并且只使用项目对应 Release 标签上、匹配当前系统与架构的文件。无第三方镜像、命令行覆盖源或关闭校验的选项。通道不可用、未发布、版本不更新、下载不完整、SHA-256 错误、文件集合或架构错误都不会替换核心。发布的 feed 与 release 的可信基础是项目 GitHub 仓库及 HTTPS，不是独立的离线代码签名。

服务重启前，先在受保护的安装目录验证包，并保留旧核心。启动后通过 TailNova 专用 LocalAPI 验证确切 daemon 版本；失败则尝试回滚并重启旧版本。进程退出时释放互斥锁。重启过程不读取或替换节点的认证文件。

### 构建交付（不自动公开发布）

只读工作流 [`desktop-core-update`](../.github/workflows/desktop-core-update.yml) 在正式 GitHub Release 或手动触发时运行；它不赋予仓库写权限，不创建公开 Release，不修改 main。手动构建可指定稳定版 `x.y.z` 和打包修订。上游适配补丁不再匹配或校验不通过时构建失败，不会回退到官方客户端。最终 Actions artifact 为 `desktop-core-release-candidate`。后续正式发布预留在 `publish` 作业：它固定跳过、没有写权限，也不推送 Release 或更新清单。

本地等效命令（示例种子 v1.106.6，打包修订 1）：

```sh
python tools/desktop/release.py build windows amd64 1 dist/core-v1.106.6-r1
python tools/desktop/release.py build windows arm64 1 dist/core-v1.106.6-r1
python tools/desktop/release.py build linux amd64 1 dist/core-v1.106.6-r1
python tools/desktop/release.py build linux arm64 1 dist/core-v1.106.6-r1
python tools/desktop/release.py feed 1.106.6 1 dist/core-v1.106.6-r1
```

维护者应核验候选包并决定是否发布。客户端的协议约定为标签 `desktop-core-v<版本>-r<修订>`，资产 `tailnova-core-<系统>-<架构>.zip`。指向新版本的公共清单应只在四个资产均可下载并校验后生效，不重复使用已发布的标签。应用安装包的种子锁（`feeds/desktop-core.json`）、Android 的发布 feed、桌面独立发布 feed 三者分开。首次公开发布前不要把占位清单误标为已发布。

### 验证桌面更新器

在 `desktop/updater` 中运行 `go test ./...`：覆盖重复检查、防降级、坏哈希和路径校验、服务启动失败后的旧核恢复、原先停止的服务不被意外启动。设置仅供测试二进制读取的 `TAILNOVA_TEST_ARCHIVE` 为本机架构的候选 ZIP 全路径，可离线运行真实包下载、校验、切换和 CLI 冒烟。Linux 需将生成的四平台清单放在 ZIP 旁；Linux 额外启动隔离的 userspace daemon，使用临时 socket 和新状态目录，不连接现有账号或修改真实系统服务。
