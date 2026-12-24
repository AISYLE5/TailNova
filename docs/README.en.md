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

On Windows and Linux, open **Shares → My shares → Add folder** to publish a folder. To browse another computer, select **Shared with me → Browse shares**. Mounting is optional. On Android, open **Settings → Taildrive** and copy the WebDAV link (`http://100.100.100.100:8080/`). Add it as WebDAV storage in Material Files. No separate username or password is required; the matching rooted ARM64 module and Taildrive access policy are required. TailNova itself does not browse or manage remote files.

If Taildrive is not enabled, open https://console.tailscale.com/admin/acls/file and merge the [Taildrive settings](taildrive/setup.en.md) into your existing policy. Keep existing network and SSH rules. The example lets devices in the same tailnet read, change, or delete files in folders you explicitly share. TailNova does not request an API token, change the policy for you, or share Downloads automatically. An empty folder list alone does not mean access is disabled.

## Additional features

### Android

- Incoming files go to the `TailNova` subfolder of Downloads by default. Choose another folder in Settings. Upgrading does not move existing files.
- Choose an outgoing interface by destination IPv4 address, protocol, and port. Matching traffic bypasses Tailscale.
- Configure routing, SSH, and wireless debugging (ADB). Check the status of local services and start or stop them.

### Windows and Linux network settings

The Network page lets you choose or advertise an exit node, allow LAN access while using one, accept Tailscale DNS, advertise or accept subnet routes, block incoming connections, open the admin or DNS console, and copy your IPv4 or IPv6 address. TailNova changes the currently active core only. Advertised routes and exit nodes may require admin approval.

### Windows

Choose the official Tailscale service or the bundled core in Settings. Only the selected service is enabled; stopping it does not start the other service. Switching restores the original official startup policy when needed. The TailNova tray holds the selected core’s normal interactive IPN session, without a separate background process. Sign in separately the first time you use the bundled core.

### Linux

Linux also uses one explicitly selected core with a persistent systemd mask on the other service. Ordered conflicting units prevent overlapping route cleanup and startup. Stopping one core does not activate the other. Switching back to official or uninstalling restores its original startup mode if TailNova masked it. Each core keeps its own node identity. Enable autostart to launch the background receiver when you sign in to the desktop.

## Acknowledgments

- [tailscale/tailscale](https://github.com/tailscale/tailscale) provides the `tailscaled` client API, Taildrop, and other core features.
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled) provided the foundation for the module design.
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn) provided the Android port, module implementation, and update mechanism.
- [zlib](https://zlib.net) provides ZIP/DEFLATE compression on Windows and Linux.

## License

TailNova is released under the [BSD 3-Clause License](https://github.com/AISYLE5/TailNova/blob/main/LICENSE).
