# Tailscaled Reborn

English | [简体中文](../README.md) · [Download](https://github.com/AISYLE5/tailscaled-reborn/releases)

Run Tailscale on rooted Android without Google Play Services. TailBridge supports file transfers, clipboard sharing with Windows and port-based bypass rules.

## Install and upgrade

Requires ARM64, Android 8.0 or later, and Magisk or KernelSU (version code ≥ 10670).

1. Download the package ending in `-full.zip`. Install it from storage in Magisk or KernelSU and reboot. The APK alone cannot start the service.
2. Open TailBridge, grant root access, enable **Run tailscaled** under **System** and sign in.

Install the new ZIP over the existing module to update both the module and app. **System → Software → Check for updates** updates only the daemon.

## Use TailBridge

- **Send** files or text to a device, or share files to TailBridge from another app.
- **Bypass** routes traffic through a chosen interface by destination IPv4 address, protocol and port. Matching traffic leaves the Tailscale tunnel. Use only on trusted networks.
- **Settings → Taildrop** opens or changes the receive folder. Files arrive silently in `Download/Tailscale` by default.
- **System** shows device addresses, network health and service status. Start, stop or restart the daemon here.

## Share with Windows

Keep the official Tailscale client installed. Open [TailBridge for Windows](../desktop/windows/Native/README.md), select **Install plugin** and set your phone as the default send device.

Text travels directly over Tailscale. Use the same account on both devices and allow TCP 43821 between them. Any eligible device on that account with port access can write to the clipboard. Files, images and folders use Taildrop.

- **PC → Phone** — Press **Ctrl+Shift+C** to send clipboard text, images, files or folders immediately without confirmation. You can also drag items onto the Tailscale tray icon.
- **Phone → PC** — Under **Send**, select one online PC, type or paste text and tap **Send text**.

**Incoming text replaces your clipboard.** After the first unlock following a reboot, your phone can receive text while locked.

**Developers** · [Development guide](DEVELOPMENT.md) · [Windows packaging](../tools/windows/README.md)

## Credits and license

Thanks to [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn), [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled), [kxxt](https://github.com/kxxt) for the Android port, and [the Tailscale project](https://github.com/tailscale/tailscale). Also thanks to the maintainers of Magisk and libsu, KernelSU, jq, and the [Outfit font](../android/app/OFL-Outfit.txt).

This independent project is not affiliated with Tailscale Inc. Tailscale is a trademark of Tailscale Inc. The project uses the [BSD 3-Clause License](../LICENSE); see [third-party notices](THIRD-PARTY-NOTICES.md) for bundled components.
