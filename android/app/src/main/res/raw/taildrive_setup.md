# First-time Taildrive setup

Open the policy file:

https://console.tailscale.com/admin/acls/file

Keep your other rules. Add the objects below to the nodeAttrs and grants arrays, creating nodeAttrs if it does not exist. Devices on the same tailnet can read, modify, or delete files in published folders. Unpublished folders are not shared. Save and return to TailNova.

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
