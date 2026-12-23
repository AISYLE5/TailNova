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

## File transfers

Sign in to the same Tailscale account on both devices and keep them online.

| Action | Android | Windows | Linux |
| --- | --- | --- | --- |
| Send files | Select files in **Send**, or share them to TailNova from another app | Copy files and press your shortcut, or drag them onto the TailNova tray icon | Copy files and press your shortcut, or install `python3-nautilus` to send from the Nautilus context menu |
| Send text or images | Enter text in **Send**, or send an image as a file | Copy text or an image and press your shortcut | Copy text or an image and press your shortcut |
| Choose a recipient | Select a device when sending | Use a default device or choose each time | Use a default device or choose each time |
| Receive transfers | Even while the screen is locked | Desktop must be unlocked | Desktop must be unlocked |

[Windows and Linux desktop guide](../desktop/README.md)

## Shared folders (Taildrive)

Choose **This computer → Share a folder** on Linux or **On this PC → Choose folder…** on Windows to publish a local directory. On Windows, select **Shared with me → Browse shares**; on Linux, choose **Access other devices → Shared with me**. The browser shows the networks, computers and shared folders you can browse; desktop mounting is optional. On Android, open **Send → Shared with me** and choose **Save** only when you want a local copy. Android still requires the supported rooted ARM64 installation; the full module includes the matching core.

No API token is required by TailNova. Open the [first-time JSON editor guide](../android/app/src/main/res/raw/taildrive_setup.md) from the shared folders screen. It shows exactly where to insert the two snippets without replacing existing network or SSH rules. Select **Open Tailscale admin console** to configure Access controls in your browser. TailNova does not open a setup wizard. An empty folder list alone does not mean access is disabled. Taildrive application grants determine who can read or edit published files; the app does not rewrite those rules or share Downloads automatically.

## Additional features

### Android

- Incoming files go to the `TailNova` subfolder of Downloads by default. Choose another folder in Settings. Upgrading does not move existing files.
- Choose an outgoing interface by destination IPv4 address, protocol, and port. Matching traffic bypasses Tailscale.
- Configure routing, SSH, and wireless debugging (ADB). Check the status of local services and start or stop them.

### Windows

When the official Tailscale service is running, TailNova uses your existing connection and device list. If the service is stopped or not installed, TailNova uses its bundled core instead. Sign in separately the first time you use it.

### Linux

As on Windows, TailNova uses the official Tailscale connection and device list while its service is running. When the service is stopped or not installed, TailNova uses its bundled core with a separate node identity. Enable autostart to launch the background receiver when you sign in to the desktop.

## Acknowledgments

- [tailscale/tailscale](https://github.com/tailscale/tailscale) provides the `tailscaled` client API, Taildrop, and other core features.
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled) provided the foundation for the module design.
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn) provided the Android port, module implementation, and update mechanism.
- [zlib](https://zlib.net) provides ZIP/DEFLATE compression on Windows and Linux.

## License

TailNova is released under the [BSD 3-Clause License](https://github.com/AISYLE5/TailNova/blob/main/LICENSE).
