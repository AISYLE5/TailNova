# Taildrive verification

Default tests use no real tailnet, user files, system services or network mounts.

- `python tests/desktop/taildrive/tutorial.py` checks both localized tutorial insertions against a synthetic policy, including existing `nodeAttrs`, the original network/SSH rules and exact read/write capability. It is also part of the packaging offline group.
- `python tests/desktop/taildrive/webdav.py <pinned-tailscale-checkout>` runs the actual upstream native WebDAV listing, file operations, permission and Unicode tests against generated temporary files and loopback only. This opt-in test requires the pinned checkout, the matching Go toolchain and pre-cached dependencies; module downloads are disabled. It neither patches the checkout nor starts the TailNova/Tailscale service. The former custom Android bridge WebDAV client fixture was retired when production switched to the native WebDAV service.
- Windows native tests load the dialog resource from a built executable in fixture mode, without querying a real service or mapping a drive. The Windows core-handoff fixture also exercises the production per-user file server with synthetic share snapshots, real loopback WebDAV, randomized token authentication, dynamic updates, withdrawal and disconnects. It never accesses a real backend or changes a system service.
- Linux `tests/desktop/linux/test.sh` includes GTK layout, exact WebDAV-address copying and scoped `taildrive.py` local-share mock workflows. Neither PC client includes a remote file-browser or mount manager.

Release acceptance requires two disposable test nodes, a dedicated synthetic policy and folders. Check access-only, read-only and read/write grants, account and backend changes, offline shares and restart behavior; do not use production folders or shares.
