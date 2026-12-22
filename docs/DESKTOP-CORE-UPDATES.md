# 桌面核心升级与发布

Windows x64/ARM64、Linux amd64/arm64 使用 TailNova 自己的更新通道。通道只更新内置 Tailscale CLI、守护进程、许可与平台配套文件（Windows 含 Wintun），不更新桌面程序、服务配置、官方客户端或账号状态。安装包仍带离线种子。首次安装即可使用独立更新器。

## 桌面应用和内核是两条通道

主窗口先列出账号、默认发送设备、收件文件夹和开机自启动，再分别显示 **TailNova 版本** 与 **Tailscale 内核**。前者显示当前应用版本，后者显示本机内置服务报告的版本；无法读取时不会拿安装种子冒充当前版本。

**TailNova 版本 → 检查更新** 只读取 `feeds/desktop-app-update.json`，不提权或安装任何软件。正式应用发布前保持 `status: unpublished`。正式发布时，先准备标签 `v<版本>` 和对应平台的安装包，再把应用清单置为 `{"schema":1,"repo":"AISYLE5/TailNova","status":"published","version":"1.2.0","platforms":["windows-amd64","windows-arm64","linux-amd64"]}`（示例）。客户端发现适配平台的新版本时可由用户打开发布页。网络错误不会显示为“已是最新”。

## 用户操作

在主窗口点 **Tailscale 内核 → 检查更新**。有新版本时先显示版本差异，确认后才请求系统授权。网络服务若正在运行会短暂中断，已停止的服务保持停止。

- 检查：`tailnova update --check`，不需要提权。
- 安装：Linux 用 `sudo tailnova update`；Windows 在管理员终端运行 `tailnova update`。
- 独立内核更新若因断电或退出中断：以管理员身份运行 `tailnova update --recover`。
- Linux 上 `apt` / `dpkg` 与独立内核更新互斥。提示忙时，等正在运行的操作完成后重试，不要删除系统锁文件；若安装或卸载脚本提示有未完成的内核事务，请先用 `sudo tailnova update --recover` 恢复。
- Windows 安装程序先完整解包，再切换文件并启动服务。若安装程序异常退出，请重新运行安装包；它会处理上次未完成的安装。此时不要用独立内核更新代替修复安装。
- 核对生效版本：`tailnova version --daemon`。桌面软件版本、上游内核版本、同一内核的 TailNova 打包修订（r1、r2 …）彼此独立。
- 完整应用安装包覆盖安装仍按该包所带版本部署；覆盖后可再次检查内核更新。

客户端通过 HTTPS 读取项目 main 分支的 `feeds/desktop-core-update.json`，并且只使用项目对应 release/tag 上、匹配当前系统与架构的文件。无第三方镜像、命令行覆盖源或关闭校验的选项。通道不可用、未发布、版本不更新、下载不完整、SHA-256 错误、文件集合或架构错误都不会替换核心。发布的 feed 与 release 的可信基础是项目 GitHub 仓库及 HTTPS，不是独立的离线代码签名。

服务重启前，先在受保护的安装目录验证包，并保留旧核心。启动后通过 TailNova 专用 LocalAPI 验证确切 daemon 版本；失败则尝试回滚并重启旧版本。进程退出时释放互斥锁。重启过程不读取或替换节点的认证文件。

## 构建交付（不自动公开发布）

只读工作流 [`desktop-core-update`](../.github/workflows/desktop-core-update.yml) 在正式 GitHub Release 或手动触发时运行；它不赋予仓库写权限，不创建公开 Release，不修改 main。手动构建可指定稳定版 `x.y.z` 和打包修订。上游适配补丁不再匹配或校验不通过时构建失败，不会回退到官方客户端。最终 Actions artifact 为 `desktop-core-release-candidate`。 后续正式发布预留在 `publish` 作业：它固定跳过、没有写权限，也不推送 Release 或更新清单。

本地等效命令（示例种子 v1.106.6，打包修订 1）：

```sh
python tools/desktop_release.py build windows amd64 1 dist/core-v1.106.6-r1
python tools/desktop_release.py build windows arm64 1 dist/core-v1.106.6-r1
python tools/desktop_release.py build linux amd64 1 dist/core-v1.106.6-r1
python tools/desktop_release.py build linux arm64 1 dist/core-v1.106.6-r1
python tools/desktop_release.py feed 1.106.6 1 dist/core-v1.106.6-r1
```

维护者应核验候选包并决定是否发布。客户端的协议约定为标签 `desktop-core-v<版本>-r<修订>`，资产 `tailnova-core-<系统>-<架构>.zip`。指向新版本的公共清单应只在四个资产均可下载并校验后生效，不重复使用已发布的标签。应用安装包的种子锁（`feeds/desktop-core.json`）、Android 的发布 feed、桌面独立发布 feed 三者分开。首次公开发布前不要把占位清单误标为已发布。

## 验证

在 `desktop/updater` 中运行 `go test ./...`：覆盖重复检查、防降级、坏哈希和路径校验、服务启动失败后的旧核恢复、原先停止的服务不被意外启动。设置仅供测试二进制读取的 `TAILNOVA_TEST_ARCHIVE` 为本机架构的候选 ZIP 全路径，可离线运行真实包下载、校验、切换和 CLI 冒烟。Linux 需将生成的四平台清单放在 ZIP 旁；Linux 额外启动隔离的 userspace daemon，使用临时 socket 和新状态目录，不连接现有账号或修改真实系统服务。
