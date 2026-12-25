# TailNova

[简体中文](../README.md) | English

Cross-platform file and text transfer and WebDAV sharing powered by Tailscale. Supports Android, Windows, and Linux with a built-in Tailscale core, eliminating the need to install the official client.

## Installation

Android requires a rooted ARM64 device running Android 8.0 or later. Install the module using Magisk or KernelSU Manager.

| File | Description |
| --- | --- |
| `TailNova-<version>-full.zip` | Full Android module, no additional downloads required |
| `TailNova-<version>.zip` | Lightweight Android module, requires an [online download](../feeds/android-core-update.json) |
| `TailNova-<version>.apk` | Standalone Android UI package, requires the module |
| `TailNova-<version>-amd64.exe` | Windows AMD64 (x86-64, common architecture) |
| `TailNova-<version>-arm64.exe` | Windows ARM64 |
| `TailNova-<version>-amd64.deb` | Linux AMD64 (x86-64, common architecture) |
| `TailNova-<version>-arm64.deb` | Linux ARM64 |

## File Transfer (Taildrop)

Both sending and receiving devices must be signed in to the same Tailscale account and remain online. Supports transferring text, images, files, and folders, with incoming transfers supported even when the screen is locked. Files are sent via Taildrop, while text is transferred directly through an encrypted tunnel.

- Android: Send content from TailNova or share content to TailNova from other apps.
- Windows / Linux: Copy content and send it using a keyboard shortcut or the system tray menu.

## Shared Folders (Taildrive)

After connecting to Tailscale and obtaining the required access permissions, shared folders can be accessed via the WebDAV URL `http://100.100.100.100:8080/`.

- Android: Access shared folders using a WebDAV-compatible client. [Material Files](https://github.com/zhanghai/MaterialFiles) is recommended for browsing shared files, and [Next Player](https://github.com/anilbeesetti/NextPlayer) for video playback.
- Windows / Linux: Supports publishing shared folders and mapping WebDAV shares as network drives.

## Bypass Rules

- Android: Supports bypass rules based on destination IPv4/CIDR, protocol, port, outgoing interface, and local IPv4 subnet. Rules can be enabled or disabled individually, or paused altogether.
- Windows / Linux: Supports up to 16 destination IPv4/CIDR rules, effective only when using an exit node. Bypass rules do not override Tailnet routes, protected routes, or administrator-enforced exit nodes.

## Platform-Specific Features

- Android: The core and background services are managed by the root module, with additional support for Tailscale SSH, wireless ADB, and web client settings.
- Windows / Linux: The core runs independently, with support for background transfers via the system tray and separate updates for the application and core.

All three platforms support exit nodes, exit node LAN access, subnet routing, Tailscale DNS, blocking incoming connections, and core updates.

## Credits

- [tailscale/tailscale](https://github.com/tailscale/tailscale): Networking core and Taildrop and Taildrive functionality.
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled): Foundation for the Android root module and core port.
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn): Code foundation for the Android application and module.
- [zlib](https://zlib.net): ZIP compression and CRC32 checksum support on Windows and Linux.

## License

This project is released under the [BSD 3-Clause License](https://github.com/AISYLE5/TailNova/blob/main/LICENSE).