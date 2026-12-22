# TailNova

[简体中文](../README.md) | English · [Download](https://github.com/AISYLE5/TailNova/releases)

Run Tailscale on rooted Android devices. TailNova supports file transfers, two-way clipboard sharing, and port-based bypass rules.

## Installation

Your phone must have an ARM64 processor, run Android 8.0 or later, and have Magisk or KernelSU installed. KernelSU requires version code 10670 or higher.

| Download | Purpose |
| --- | --- |
| `TailNova-<version>-full.zip` | Full package. Includes the APK, root module, and networking core for offline installation. |
| `TailNova-<version>.zip` | Lightweight module. Downloads and verifies the networking core during installation. [Update feed](../feeds/tailscaled-update.json) |
| `TailNova-<version>-amd64.exe` | Windows x64 installer with the bundled core, CLI and Wintun driver. |
| `TailNova-<version>-arm64.exe` | Windows ARM64 installer with native ARM64 core, CLI and Wintun driver. |
| `TailNova-<version>-amd64.deb` | Linux amd64 (x86-64) Debian package with its own core, CLI and systemd service. |
| `TailNova-<version>-arm64.deb` | Linux ARM64 (aarch64) Debian package with native ARM64 core, CLI and systemd service. |

1. In the Magisk or KernelSU manager, install the full package from local storage, then restart your phone.
2. Open TailNova, grant root access, and sign in to your Tailscale account.

## Using TailNova

- **Send** — Choose a device to send files or text to. You can also share files with TailNova from other apps.
- **Bypass** — Specify an outgoing network interface based on the destination IPv4 address, protocol, and port. Matching traffic bypasses Tailscale.
- **Settings** — Configure routing, SSH, and wireless debugging, and choose where to save incoming files.
- **System** — Check the status of local services and start or stop them.

## Sharing between devices

No official client installation is required. On Windows run the installer, then run `tailnova up` in a new terminal (or open TailNova and choose **Sign in** under **Account**). On Linux install the .deb, then run `sudo tailnova up` and follow the login URL.

Transfer in either direction between two Windows PCs, two Linux PCs, or a Windows and a Linux PC. Both desktop clients can also exchange data with Android. Use online, untagged devices under the same Tailscale account. For text, run TailNova on both devices and allow TCP 43821 over Tailscale. Taildrop delivers files, PNG images and zipped folders.

- The Windows and Linux clients share the same layout and core features: pick a default device, send clipboard text, images, files, or folders, and keep the background service after closing the window. Use the tray menu to reopen the window, send the clipboard, or quit. Windows additionally accepts files and text dropped onto its own TailNova tray icon.
- **Send from a PC** — Press `Ctrl+Shift+Space` or click **Send clipboard** in the window. Choose **Ask every time** as the default device to pick a device for each send. Windows also supports tray drag and drop; Linux also offers a Nautilus context menu.
- **Receive on a PC** — Incoming text is copied to the clipboard automatically; files arrive through **File receiving** automatically.

Incoming text is automatically copied to the clipboard. Your phone can receive text even when locked; the Windows and Linux clients write to the desktop clipboard while the session is unlocked. File receiving is always on in the background; use the File receiving card to change the receive folder. See the [Windows client notes](../desktop/windows/README.md) and the [Linux client notes](../desktop/linux/README.md).

## Acknowledgments

- [tailscale/tailscale](https://github.com/tailscale/tailscale) provides core features including the `tailscaled` client API and Taildrop.
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled) provided the foundation for the module design.
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn) provided the Android port, module implementation, and update mechanism.
- [zlib](https://zlib.net) provides ZIP/DEFLATE compression on Windows and Linux.

## License

TailNova is released under the [BSD 3-Clause License](https://github.com/AISYLE5/TailNova/blob/main/LICENSE).
