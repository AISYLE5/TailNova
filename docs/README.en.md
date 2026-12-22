# TailNova

[简体中文](../README.md) | English

Run Tailscale on rooted Android devices. Send files and text between Android, Windows, and Linux devices.

## Installation

On Android, you need an ARM64 device running Android 8.0 or later, with either Magisk or KernelSU installed. For KernelSU, the minimum version code is 10670.

| Download | What it's for |
| --- | --- |
| `TailNova-<version>-full.zip` | Full Android module. Includes everything you need for installation; no additional downloads are required. |
| `TailNova-<version>.zip` | Lightweight Android module. During installation, it [downloads the Tailscale core](../feeds/tailscaled-update.json) and verifies it. |
| `TailNova-<version>-amd64.exe` | Windows installer for AMD64 (x86-64). Choose this for most PCs. |
| `TailNova-<version>-arm64.exe` | Windows installer for ARM64 (AArch64) devices. |
| `TailNova-<version>-amd64.deb` | Linux package for AMD64 (x86-64). Choose this for most PCs. |
| `TailNova-<version>-arm64.deb` | Linux package for ARM64 (AArch64) devices. |

The Windows and Linux clients include the Tailscale core, so you don't need to install the official Tailscale client.

Android can receive transfers even when the screen is locked. On Windows and Linux, the desktop session must be unlocked to receive transfers.

## Android

- **Send**: Choose a device and send it files or text. You can also share files to TailNova from other apps.
- **Bypass**: Choose an outgoing network interface for traffic matching a destination IPv4 address, protocol, and port. Matching traffic bypasses Tailscale.
- **Settings**: Configure routing, SSH, and wireless debugging. Choose where to save incoming files.
- **System**: Check the status of local services and start or stop them.

## Windows and Linux

Use a customizable keyboard shortcut to send text, images, or files from the clipboard.

Set a default destination device or choose one each time you send.

On Windows, you can also send files by dragging them onto the TailNova icon in the system tray.

[Windows client guide](../desktop/windows/README.md)

[Linux client guide](../desktop/linux/README.md)

## Acknowledgments

- [tailscale/tailscale](https://github.com/tailscale/tailscale) provides the `tailscaled` client API, Taildrop, and other core features.
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled) provided the foundation for the module design.
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn) provided the Android port, module implementation, and update mechanism.
- [zlib](https://zlib.net) provides ZIP/DEFLATE compression on Windows and Linux.

## License

TailNova is released under the [BSD 3-Clause License](https://github.com/AISYLE5/TailNova/blob/main/LICENSE).
