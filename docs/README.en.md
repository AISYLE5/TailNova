# Tailscaled Reborn

English | [简体中文](../README.md) · [Download](https://github.com/AISYLE5/tailscaled-reborn/releases)

Run Tailscale on rooted Android without Google Play Services. TailBridge supports file transfers, clipboard sharing with Windows and port-based bypass rules.

## Install and upgrade

Requires ARM64, Android 8.0 or later, and Magisk or KernelSU. KernelSU requires version code 10670 or later.

| Download | Purpose |
| --- | --- |
| `Tailscaled-Reborn-<version>-full.zip` | **Recommended for installs and upgrades.** Includes the APK, root module, daemon and jq for offline installation. |
| `Tailscaled-Reborn-<version>.zip` | Slim module. Downloads and verifies the daemon and jq during installation. Use the full package when the [update feed](../tailscale-latest.json) says `unpublished`. |
| `TailBridge-<version>.apk` | Updates the Android interface only. Requires a compatible root module. |
| `TailBridge.exe` | Windows x64 companion. Keep the official Tailscale client installed. |

1. Download the package ending in `-full.zip`. Install it from storage in Magisk or KernelSU and reboot. Recovery installation is unsupported.
2. Open TailBridge, grant root access, enable **Run tailscaled** under **System** and sign in.

Wait for transfers to finish, install the new full ZIP over the existing module and reboot. The upgrade briefly interrupts the tunnel and preserves sign-in state and module settings. **System → Software → Check for updates** updates only the daemon.

If the service is running but the device is offline, check network access and DNS, then run the [read-only diagnostics](DEVELOPMENT.md#运行检查).

## Use TailBridge

- **Send** files or text to a device, or share files to TailBridge from another app.
- **Bypass** routes traffic through a chosen interface by destination IPv4 address, protocol and port. Matching traffic leaves the Tailscale tunnel. Use only on trusted networks.
- **Settings → Taildrop** opens or changes the receive folder. Files arrive in `Download/Tailscale` by default and post a notification; tap it to open the current receive folder. Allow notifications on Android 13 and later.
- **System** shows device addresses, network health and service status. Start, stop or restart the daemon here.

## Share with Windows

Keep the official Tailscale client installed. Open [TailBridge for Windows](../desktop/windows/Native/README.md), select **Install plugin** and set your phone as the default send device.

Text travels directly over Tailscale. Both devices must be online, untagged and signed in to the same account. Allow TCP 43821 between them. Any eligible device on that account with port access can write to the clipboard. Files, images and folders use Taildrop.

- **PC → Phone** — Press **Ctrl+Shift+C** to send clipboard text, images, files or folders immediately without confirmation. You can also drag items onto the Tailscale tray icon.
- **Phone → PC** — Under **Send**, select one online PC, type or paste text and tap **Send text**.

**Incoming text replaces your clipboard.** After the first unlock following a reboot, your phone can receive text while locked.

## Development and maintenance

- [Architecture and measurements](ARCHITECTURE.md) · [Original assessment](BASELINE.md)
- [Build, configuration and tests](DEVELOPMENT.md) · [Windows packaging](../tools/windows/README.md)
- [Native Windows client](../desktop/windows/Native/README.md) · [Optional PowerShell scripts](../desktop/windows/scripts/README.md)

## Credits and license

Thanks to [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn), [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled), [kxxt](https://github.com/kxxt) for the Android port, and [the Tailscale project](https://github.com/tailscale/tailscale). Also thanks to the maintainers of Magisk and libsu, KernelSU, jq, and the [Outfit font](../android/app/OFL-Outfit.txt) used in earlier releases.

This independent project is not affiliated with Tailscale Inc. Tailscale is a trademark of Tailscale Inc. The project uses the [BSD 3-Clause License](../LICENSE); see [third-party notices](THIRD-PARTY-NOTICES.md) for bundled components.
