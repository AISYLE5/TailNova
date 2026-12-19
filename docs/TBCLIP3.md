# TBCLIP3 试验协议与威胁模型

仅用于双端显式配对。当前每个安装实例绑定一个设备。双方通过独立可信渠道核对对方的完整 X25519 公钥和账号、节点 ID。投递目录、文件名、文件内容及 IP 均不可信。信任本机用户私有配置、Root、操作系统、Tailscale 状态及父子进程匿名管道。无法防御本机管理员、已控制的授权设备、文件删除、阻塞投递或流量分析。

配对文件 peer 的三个空格分隔字段依次是本端和对端的 UserID:NodeID、对端公钥（64 位小写十六进制）。存在配置时禁用整个实例的 v2 文本收发。撤销用 disabled 覆盖 peer 并重启，显式回退需移走配对目录再重启。身份私钥属于设备凭据，与仅驻留内存的会话密钥分离。未经独立评审不得默认启用。

## 编码

文件名 TBCLIP3-<随机 128 位小写十六进制>.tbclip。文件体为 ASCII，无换行。下列字段以竖线分隔，整数为规范十进制。上限 350000 字节。

    TBCLIP3|类型|会话ID|消息ID|序号|Unix毫秒|发送方|接收方|标准带填充Base64

ID 各为 32 位小写十六进制，身份为配对文件中的账号和节点标识。头部含最后一个竖线。有效期 120 秒，最多允许快 15 秒。HELLO、KEY 序号为 0，Noise_KK_25519_AESGCM_SHA256 采用双方预先确认的设备公钥，HELLO 头部作为 prologue，两条握手消息分别携带各自完整头部作为受认证负载。握手限时 30 秒。每个发送方向独立发起，允许交叉握手。每个新会话使用独立随机 ID 和新握手，两条 Split 密钥依次用于 DATA、ACK。密钥代等于会话 ID。每代至多 24 小时或每方向 10000 条，任一阈值触发完整重握手，因此不跨代保留 7 天或 31 天的旧密钥。

DATA、ACK 使用 Noise transport cipher，序号从 1 起作为库的 uint64 nonce，头部为 AAD。明文分别为 1 至 262144 字节无 NUL 的 UTF-8 文本和 WRITTEN、UNVERIFIED、REJECTED、EXPIRED 之一。接收端只应用更新序号，旧序号不得覆盖。相同 DATA 重传返回缓存的原 ACK 密文。无法验证写入返回 UNVERIFIED。认证失败丢弃，不回送未认证错误。超时不自动重发文本，下一次显式发送重新协商。重启丢弃会话。双端通过相同 Go 实现共享编码，平台只通过本地管道处理命令和系统剪贴板。

## 安装与撤销

1. 用 Go 1.26 或更新版本构建。Android 模块包含 ARM64 的 `/data/adb/tailscale/bin/tbclip3`，Windows 构建产物位于 `build/native/tbclip3.exe`。Windows 将这个助手复制到仅当前用户和 SYSTEM 可访问的 `%LOCALAPPDATA%\TailBridge\TBCLIP3`，避免从下载目录启动配套进程。
2. Android 使用 Root 身份，将 `/data/adb/tailscale/tbclip3` 作为配置目录，权限 0700。Windows 使用上一步的私有目录。两端分别在本机执行 `tbclip3 init <配置目录>`，仅交换输出的公钥。已有配置用 `tbclip3 public <配置目录>` 查看公钥。不要复制或上传 identity 文件。设备凭据依赖本地文件访问控制，未使用硬件密钥库。
3. 从双方本机的 `tailscale status --json` 核对 Self.UserID、Self.ID 和对应 Peer。须为同账号的 Windows 与 Android 设备。通过可信通道核对公钥后，按上述字段顺序分别写入配置目录下的 `peer` 文件，使用 ASCII，无 BOM。两端的本端与对端字段顺序相反。配对范围只涉及文本。
4. 重启两个接收进程。启动时若没有配对文件，文本沿用 TBCLIP2，信任范围包含同账号在线设备。配对后，收到其他设备的文本不会回退到旧协议。账号变化或重新注册节点后须重新核对身份。单端重启可能导致旧会话的首次发送等待 30 秒后超时，不要在未核对目标剪贴板时重复发送。
5. 撤销时将 peer 的内容改为 `disabled`，重启两端接收进程。若要恢复旧版兼容，先停接收进程，将配置目录整体移入私有备份目录，再重启。恢复 TBCLIP2 会扩大可接收文本的设备范围。

## 接收与验收

Android 首次解锁后，主用户锁屏或熄屏仍立即写入，系统拒绝时不补写。接收器不读取剪贴板。Android 正常返回 UNVERIFIED 表示 Binder 调用已返回，未独立确认内容。Windows 成功设置 CF_UNICODETEXT 才返回 WRITTEN。每个方向同时只有一条在途 DATA，接收端只保留最近一条的回执。重复消息使用新的随机文件名。

FileObserver 监听最终文件关闭和重命名，15 秒检查监听目录。脚本仍负责主动拉取、兼容处理、普通文件和清理，默认每 2 秒一轮。Root 的 run/clip.receipts 环形文件最多保存 256 条协议文件的 SHA-256 摘要。它只用于跳过重复 IPC，不充当身份认证。Windows 用目录通知触发扫描，文件占用时从 20 毫秒开始退避。

本地验证入口包括 `go -C clipboard test ./...`、`sh tests/android.sh`、`sh tests/clipboard/receive.sh` 和 `./tests/clipboard/test.ps1`。真实设备验收应分别报告首次握手和热会话的回执往返、失败数以及独立确认写入的次数。USB 供电锁屏结果不能代表深度休眠、DERP 或待机耗电。
