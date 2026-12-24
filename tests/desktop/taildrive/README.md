# Taildrive verification

Default tests use no real tailnet, user files, system services or network mounts.

- `python tests/desktop/taildrive/tutorial.py` checks both localized tutorial insertions against a synthetic policy, including existing `nodeAttrs`, the original network/SSH rules and exact read/write capability. It is also part of the packaging offline group.
- `python tests/desktop/taildrive/webdav.py <pinned-tailscale-checkout>` runs the actual upstream native WebDAV listing, file operations, permission and Unicode tests against generated temporary files and loopback only. This opt-in test requires the pinned checkout, the matching Go toolchain and pre-cached dependencies; module downloads are disabled. It neither patches the checkout nor starts the TailNova/Tailscale service. The former custom Android bridge WebDAV client fixture was retired when production switched to the native WebDAV service.
- Windows native tests load the dialog resource from a built executable in fixture mode, without querying a real service or mapping a drive.
- Linux `tests/desktop/linux/test.sh` includes GTK layout and `taildrive.py` mock workflows. `tests/desktop/linux/taildrive-mount.py` is separate opt-in integration: create **new network and private mount namespaces** inside a disposable Linux VM, assign `100.100.100.100/32` only to loopback in that namespace, then set `TAILNOVA_TEST_REAL_MOUNT=1` and as an ordinary desktop user pass the rclone executable and the original network/mount namespace inode numbers. It refuses root or the original namespaces and uses generated files only.

Release acceptance requires two disposable test nodes, a dedicated synthetic policy and folders. Check access-only, read-only and read/write grants, account and backend changes, offline shares and restart behavior; do not use production folders or shares.
