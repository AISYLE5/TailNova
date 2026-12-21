# TailNova

[简体中文](../README.md) | English · [Download](https://github.com/AISYLE5/TailNova/releases)

Run Tailscale on rooted Android devices. TailNova supports file transfers, two-way clipboard sharing, and port-based bypass rules.

## Installation

Your phone must have an ARM64 processor, run Android 8.0 or later, and have Magisk or KernelSU installed. KernelSU requires version code 10670 or higher.

| Download | Purpose |
| --- | --- |
| `TailNova-<version>-full.zip` | Full package. Includes the APK, root module, and networking core for offline installation. |
| `TailNova-<version>.zip` | Lightweight module. Downloads and verifies the networking core during installation. [Update feed](../feeds/tailscaled-update.json) |
| `TailNova-<version>.exe` | Windows x64 plugin. Requires the [official Tailscale client](https://github.com/tailscale/tailscale). |

1. In the Magisk or KernelSU manager, install the full package from local storage, then restart your phone.
2. Open TailNova, grant root access, and sign in to your Tailscale account.

## Using TailNova

- **Send** — Choose a device to send files or text to. You can also share files with TailNova from other apps.
- **Bypass** — Specify an outgoing network interface based on the destination IPv4 address, protocol, and port. Matching traffic bypasses Tailscale.
- **Settings** — Configure routing, SSH, and wireless debugging, and choose where to save incoming files.
- **System** — Check the status of local services and start or stop them.

## Sharing between your phone and PC

Install the official Tailscale client, then download `TailNova-<version>.exe` to install the plugin.

Text is sent directly over the Tailscale network. Files, images, and folders are transferred via Taildrop.

- **PC → Phone** — Press your custom keyboard shortcut to send text, images, files, or folders from the clipboard. You can also drag items onto the Tailscale system tray icon.
- **Phone → PC** — On the Send page, select a device, then enter text or choose files to send.

Incoming text is automatically copied to the clipboard. Your phone can receive text even when locked.

Linux support is planned for a future release.

## Acknowledgments

- [tailscale/tailscale](https://github.com/tailscale/tailscale) provides core features including the `tailscaled` client API and Taildrop.
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled) provided the foundation for the module design.
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn) provided the Android port, module implementation, and update mechanism.
- [zlib](https://zlib.net) provides ZIP/DEFLATE compression on Windows.

## License

TailNova is released under the [BSD 3-Clause License](https://github.com/AISYLE5/TailNova/blob/main/LICENSE).
