# TailNova

[简体中文](../README.md) | English

TailNova uses Tailscale to transfer files and text between Android, Windows, and Linux, and also lets you access folders shared by computers using WebDAV.

## Installation

Android requires a rooted ARM64 device running Android 8.0 or later. Install the module in Magisk or KernelSU Manager (flashing from recovery is not supported); KernelSU requires version code 10670 or later. The module includes the APK and attempts to install it automatically. After rebooting, open TailNova and grant root permission.

| Download | Purpose |
| --- | --- |
| `TailNova-<version>-full.zip` | Full Android module, with no additional downloads required during installation |
| `TailNova-<version>.zip` | Lightweight Android module, includes the APK and requires an [online download](../feeds/tailscaled-update.json) during installation |
| `TailNova-<version>.apk` | Standalone Android app installer, requires the matching module |
| `TailNova-<version>-amd64.exe` | Windows x86-64 installer for 64-bit devices with Intel or AMD processors (common) |
| `TailNova-<version>-arm64.exe` | Windows ARM64 installer for 64-bit ARM devices |
| `TailNova-<version>-amd64.deb` | Linux x86-64 package for 64-bit devices with Intel or AMD processors (common) |
| `TailNova-<version>-arm64.deb` | Linux ARM64 package for 64-bit ARM devices |

TailNova includes the Tailscale core, so you do not need to install the official client. On Android, the root module handles network connectivity and background transfers without keeping the APK running. With notification permission enabled, you can open the receive folder by tapping a file receipt notification.

## File transfers (Taildrop)

Devices sending and receiving files or text must be signed in to the same Tailscale account and stay online. Files are transferred through Taildrop; clipboard text is transferred directly over TCP `43821` within the Tailscale tunnel.

| Action | Android | Windows & Linux |
| --- | --- | --- |
| Send text | Type or paste text on the **Send** page, then send it | Copy text and press the shortcut or select **Send clipboard** from the tray |
| Send files | Select files, or share them to TailNova from another app | Copy files or folders and press the shortcut or select **Send clipboard**; you can also send files directly using `--send-files` |
| Choose a recipient | Select each time you send | Select each time you send or set a default device |
| Receive text | Automatically receive text and write it to the system clipboard | Automatically receive text and write it to the system clipboard |
| Receive files | Automatically receive files even while locked | Automatically receive files even while locked |

The default desktop sending shortcut is `Ctrl+Shift+Space` and can be changed in Settings. Clipboard images are sent as PNG files, and folders as ZIP files.

## Shared folders (Taildrive)

| Action | Android | Windows & Linux |
| --- | --- | --- |
| Share local folders | Sharing local folders is not supported | After initial authorization, select a local folder to share in **Shares** |
| Access folders on other devices | Copy the WebDAV link and access it using a WebDAV client such as Material Files | Copy the WebDAV address and mount it as a network drive yourself |

The WebDAV address is `http://100.100.100.100:8080/`, with no separate username or password required.

When using the bundled core on Windows, the TailNova tray in the currently signed-in user's session starts the file-sharing service on demand, accessing folders with regular user privileges. Closing the main window or locking the screen does not interrupt sharing. Exiting the tray, signing out, or disconnecting the desktop session stops the file-sharing service. When using the official core, the official client provides the file-sharing service. See the [desktop guide](../desktop/README.md#taildrive-共享文件夹) for details.

## Bypass rules

On Android, **Network → Bypass rules** opens a dedicated rule management page. Rules can match a destination IPv4 address/CIDR, TCP or UDP, destination ports, and an outgoing interface. You can also specify the local IPv4 subnet to which a rule applies, enable or disable individual rules, or pause all rules. On Windows and Linux, **Network → Bypass rules** supports up to 16 destination IPv4 addresses or CIDRs. When using the bundled core and an exit node, permitted matching traffic is returned to the system's local routing. If no exit node is in use, the rules are only saved. Desktop bypass rules do not support ports, domains, or specific applications. They do not apply to the official core and cannot bypass the Tailnet, protected routes, or administrator-mandated exit nodes.

## Platform differences

| Feature | Android | Windows | Linux |
| --- | --- | --- | --- |
| Network connection | Uses the core provided by the root module; start, stop, or restart the daemon on the **System** page | Choose the official or bundled core in **Settings → Connection backend**; the two services are persistently mutually exclusive | Same as Windows, with the other service persistently masked by systemd |
| Default receive folder | `TailNova` subfolder of the system Downloads folder; can be changed in Settings | Bundled core: `TailNova` subfolder of Downloads, configurable; official service: Downloads, not configurable in TailNova | `TailNova` subfolder of the system Downloads folder; can be changed in Settings with either core |
| Background startup | The root module starts the background service at boot, without opening the APK | Enable **Start at boot** to start the tray receiver when the current user signs in to Windows | Enable **Start at boot** to start the background receiver when the current user signs in to the graphical desktop |
| App and core updates | Check for updates, update, or roll back the module's tailscaled on the **System** page; the APK is installed with the module, or the matching APK can be installed manually | Check for app installer and bundled core updates separately in **Settings**; update the official core through official Tailscale | Same as Windows |

The official desktop service and the bundled core use independent node identities. Sign in separately the first time you switch to the bundled core. Switching cores briefly interrupts the network connection, does not migrate node identities, and does not automatically start the other service when the current service stops. Closing the main window does not stop the background receiver. Exiting TailNova from the tray stops desktop transfers, while the system network service runs independently.

All three platforms can choose or advertise an exit node, allow LAN access while using an exit node, advertise or accept subnet routes, accept Tailscale DNS, block incoming connections, open the admin and DNS consoles, and copy the device's IPv4/IPv6 addresses. On Android, the consoles and addresses are on the **System** page; on desktop, they are on the **Network** page. Android can also manage Tailscale SSH, wireless debugging (ADB), and the web client in **Settings**.

[Windows and Linux desktop guide](../desktop/README.md)

## Acknowledgments

- [tailscale/tailscale](https://github.com/tailscale/tailscale): the tailscaled client and core features such as Taildrop and Taildrive
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled): the foundation for the module design
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn): portions of the Android app and module code
- [zlib](https://zlib.net): ZIP/DEFLATE compression on Windows and Linux

## License

TailNova is released under the [BSD 3-Clause License](https://github.com/AISYLE5/TailNova/blob/main/LICENSE).
