# TailNova

[简体中文](../README.md) | English

Cross-platform file and text transfer and WebDAV sharing powered by Tailscale, supporting Android, Windows, and Linux. Includes a built-in Tailscale core, eliminating the need to install the official client.

## Installation

Download the installer from [GitHub Releases](https://github.com/AISYLE5/TailNova/releases/latest) and [verify its signature](CORE-UPDATES.md#首次安装制品的独立签名). On Windows and Linux, stop the official Tailscale service if it is running. See the [desktop guide](../desktop/README.md) for setup instructions.

Android requires a rooted ARM64 device running Android 8.0 or later. Install the module using Magisk or KernelSU to connect to the Tailscale network without occupying the system VPN slot.

| File | Description |
| --- | --- |
| `TailNova-<version>-full.zip` | Full Android module, no additional downloads required |
| `TailNova-<version>.zip` | Lightweight Android module, requires an [online download](../feeds/android-core-update.json) |
| `TailNova-<version>.apk` | Standalone Android UI package, requires the module |
| `TailNova-<version>-amd64.exe` | Windows AMD64 (x86-64) |
| `TailNova-<version>-arm64.exe` | Windows ARM64 (AArch64) |
| `TailNova-<version>-amd64.deb` | Linux AMD64 (x86-64) |
| `TailNova-<version>-arm64.deb` | Linux ARM64 (AArch64) |

## File Transfer (Taildrop)

Files and images are sent via Taildrop. Windows and Linux also support sending folders. On Android, transfer progress and cancellation controls are available only in the notification shade. Allow notifications and enable the Sending channel. Text is transferred directly through an encrypted tunnel and can be received even when the device is locked.

- Android: Send content directly from TailNova or share content to TailNova from other apps.
- Windows / Linux: Copy content and send it using a keyboard shortcut or the system tray menu.

## Folder Sharing (Taildrive)

After [configuring access permissions](https://tailscale.com/docs/features/taildrive), share folders via the WebDAV endpoint `http://100.100.100.100:8080/`.

- Android: Access shared folders using a WebDAV-compatible client. [Material Files](https://github.com/zhanghai/MaterialFiles) is recommended for browsing shared files, and [Next Player](https://github.com/anilbeesetti/NextPlayer) for video playback.
- Windows / Linux: Supports sharing local folders. The WebDAV endpoint can be manually mapped as a network drive or mounted as a local directory.

## Networking Features

- Exit Nodes: Route internet traffic through a designated node, with support for local network access while using an exit node.
- Subnet Routing: Access devices on other local networks through a designated node without installing Tailscale on every device.
- Bypass Rules: Configure bypass rules using IPv4/IPv6 addresses or CIDR ranges, allowing selected traffic to bypass the Tailscale tunnel and connect directly through the system's default network route or a specified network interface. Android and Linux additionally support traffic matching by protocol and port.
- Remote Access: Android supports wireless ADB and can enable SSH when supported by the core.

## Credits

- [tailscale/tailscale](https://github.com/tailscale/tailscale): Networking core, Taildrop, and Taildrive functionality.
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled): Foundation for the Android root module and core porting.
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn): Foundation for the Android application and module code.
- [zlib](https://zlib.net): ZIP compression and CRC32 checksum support on Windows and Linux.

## License

This project is licensed under the [BSD 3-Clause License](https://github.com/AISYLE5/TailNova/blob/main/LICENSE).
