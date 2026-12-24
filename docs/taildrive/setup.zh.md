# Taildrive 首次配置

打开配置文件：

https://console.tailscale.com/admin/acls/file

保留其他规则。将下面的对象添加到现有的 nodeAttrs 和 grants 数组；如无 nodeAttrs，先创建该数组。同一 tailnet 内的设备可以读取、修改或删除主动共享文件夹中的文件，不会开放未共享的文件夹。保存后返回 TailNova。

nodeAttrs:

```json
{
  "target": ["*"],
  "attr": ["drive:share", "drive:access"]
}
```

grants:

```json
{
  "src": ["*"],
  "dst": ["*"],
  "app": {
    "tailscale.com/cap/drive": [
      {"shares": ["*"], "access": "rw"}
    ]
  }
}
```
