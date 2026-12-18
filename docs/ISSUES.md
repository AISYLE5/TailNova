# 已知问题

- **GitHub Actions 发布的 APK 可能无法覆盖安装。** 当前仓库的发布流程未配置 `TAILBRIDGE_KEYSTORE_B64`。干净的 CI 构建会生成新签名，Android 不允许用不同签名的 APK 覆盖已安装版本。本地使用同一签名密钥的构建不受此问题影响；发版前应配置与已安装版本匹配的签名密钥。[发布流程](../.github/workflows/release.yml)
- **Taildrop 收件数不实时更新。** 应用每次启动后，设置页只成功读取一次收件数；随后收到的文件不一定反映在这个数字里。以接收文件夹里的文件为准。
- **Android 接收端按间隔轮询。** Taildrop 接收脚本默认每 2 秒轮询一次，这不是端到端传输耗时的上限。[接收脚本](../android/module/tailscale/scripts/tailscaled.receive)
- **守护进程异常退出后不会立刻重启。** 进程监控默认每 30 秒检查一次；用户主动停止的进程不会被拉起。[进程监控](../android/module/tailscale/scripts/keepalive.sh)
- **开机网络未就绪时，更新检查仍可能延迟。** 当前默认最多尝试 30 次，两次尝试间隔 30 秒。暂时无法访问发布清单不等于没有更新；联网后可在「系统 → 软件 → 检查更新」手动检查。[更新脚本](../android/module/tailscale/scripts/tailscaled.update)
- **手机锁定时不会写入 Windows 发来的文本。** 当前检查的是设备是否锁定，而不是屏幕是否亮起。若发送超时，请先解锁手机再重试，不需要把 TailBridge 打开到前台。

## 待验证

- **手机 → Windows 的实际发送延迟。** 旧版测出的耗时来自旧发送路径，当前路径的端到端耗时尚未单独测量。
