# 第一次设置 Taildrive：让自己的设备只读 docs

适用：电脑和访问设备登录同一 Tailscale 用户，设备未打标签。这个例子只给该用户从自己的设备读取自有电脑上名为 docs 的共享，不向整个网络开放。已有的其他授权仍然生效；一条只读规则不会收回已有写权限。

1. 打开正确的编辑器。点「前往 Tailscale 管理台」→ Access controls → JSON editor。先备份当前文本。默认的 {"src":["*"],"dst":["*"],"ip":["*"]} 只处理网络连接，不能代替文件权限。保留它、ssh 和其他现有规则；不要用下面的片段覆盖整页。

2. 开启设备能力。在顶层 "grants": [ 这一行前面插入片段 ①，让 nodeAttrs 和 grants 同级。把 you@example.com 换成两台设备实际登录的 Tailscale 用户邮箱。如果已有 nodeAttrs，只往它的数组里添加 target/attr 对象，不要再建同名字段。

```jsonc
"nodeAttrs": [
  {
    "target": ["you@example.com"],
    "attr": ["drive:share", "drive:access"]
  }
],
```

3. 指定可读文件夹。在已有的 "grants": [ 后、默认网络规则前插入片段 ②。替换第二处邮箱。docs 是你在 TailNova 发布时填写的「共享名称」，不是本机文件路径；如果改名，这里也要一致。autogroup:self 指该用户自己的设备，ro 是只读。

```jsonc
{
  "src": ["you@example.com"],
  "dst": ["autogroup:self"],
  "app": {
    "tailscale.com/cap/drive": [
      {"shares": ["docs"], "access": "ro"}
    ]
  }
},
```

4. 保存并验证。两段末尾的逗号用于接上原有内容。用编辑器的保存按钮提交；若报错，先检查插入层级、逗号和重复字段。电脑打开 TailNova → 共享，选择本机文件夹并以 docs 发布。手机或另一台电脑刷新「共享给我的」，打开该文件夹并试读一个文件。

看不到？先确认电脑在线、确实发布了 docs、两处邮箱正确。管理页只读时，请有策略编辑权限的管理员或通过管理该策略的 GitOps 流程提交。带标签的设备或跨用户共享不适用这个自有设备示例；不要为排错改成全网可写。

官方说明：https://tailscale.com/docs/features/taildrive
