# Set up Taildrive: read your own docs share

Use this example when both devices use the same Tailscale account and neither is tagged. It grants that user read access to a share named docs on their own devices, not to the entire network. Other grants still apply; a read-only rule does not revoke existing write access.

1. Open the Tailscale admin console → Access controls → JSON editor. Back up the current text. The default {"src":["*"],"dst":["*"],"ip":["*"]} rule permits network connections, not file access. Keep it, ssh and your other rules. Do not replace the entire policy with these fragments.

2. Enable device capabilities. Insert fragment ① immediately before the top-level "grants": [ line so nodeAttrs and grants are siblings. Replace you@example.com with the Tailscale login email used on both devices. If nodeAttrs already exists, append just the target/attr object to its array; do not add the key twice.

```jsonc
"nodeAttrs": [
  {
    "target": ["you@example.com"],
    "attr": ["drive:share", "drive:access"]
  }
],
```

3. Grant access to one share. Insert fragment ② immediately after the existing "grants": [ and before the default network rule. Replace the email again. docs is the share name you enter in TailNova, not a local path. If you rename the share, update this rule. autogroup:self means the user's own devices; ro means read-only.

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

4. Save and verify. The trailing commas join the snippets to the existing entries. Use the editor's save button; if validation fails, check the nesting, commas and duplicate keys. In TailNova on the computer, open Shares and publish a local folder as docs. On your phone or another computer, refresh Shared with me and open a file in that folder.

Nothing visible? Check that the computer is online, docs is published and both email values are correct. If the editor is read-only, ask a policy administrator or use the GitOps workflow that manages the policy. Tagged devices and sharing with other users need different selectors; don't grant everyone write access to troubleshoot.

Official guide: https://tailscale.com/docs/features/taildrive
