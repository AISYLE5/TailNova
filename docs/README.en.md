# TailNova

[简体中文](../README.md) | English

TailNova uses Tailscale to transfer files and text between Android, Windows, and Linux, and also lets you access folders shared by computers using WebDAV.

## Installation

Android requires a rooted ARM64 device running Android 8.0 or later. Install the module in Magisk or KernelSU Manager (flashing from recovery is not supported); KernelSU requires version code 10670 or later. The module includes the APK and attempts to install it automatically. After rebooting, open TailNova and grant root permission. If only the APK is installed or the module is unreachable, only the Send recovery page is available. The other pages become available after a successful module status response.

| Download | Purpose |
| --- | --- |
| `TailNova-<version>-full.zip` | Full Android module, with no additional downloads required during installation |
| `TailNova-<version>.zip` | Lightweight Android module, includes the APK and requires an [online download](../feeds/android-core-update.json) during installation |
| `TailNova-<version>.apk` | Standalone Android app installer, requires the matching module |
| `TailNova-<version>-amd64.exe` | Windows x86-64 installer for 64-bit devices with Intel or AMD processors (common) |
| `TailNova-<version>-arm64.exe` | Windows ARM64 installer for 64-bit ARM devices |
| `TailNova-<version>-amd64.deb` | Linux x86-64 package for 64-bit devices with Intel or AMD processors (common) |
| `TailNova-<version>-arm64.deb` | Linux ARM64 package for 64-bit ARM devices |

TailNova includes the Tailscale core, so you do not need to install the official client. On Android, the root module handles network connectivity and background transfers without keeping the APK running. With notification permission enabled, you can open the receive folder by tapping a file receipt notification. The top bar shows the native Tailscale connection state. The device card on the **System** page shows only device and address information; the **Services** group starts, stops or restarts the Tailscale service. The supervisor recovers from actual core process exits, without custom network health probes.

## File transfers (Taildrop)

Devices sending and receiving files or text must be signed in to the same Tailscale account and stay online. Files are transferred through Taildrop; clipboard text is transferred directly over TCP `43821` within the Tailscale tunnel.

| Action | Android | Windows & Linux |
| --- | --- | --- |
| Send text | Type or paste text on the **Send** page, then send it | Copy text and press the shortcut or select **Send clipboard** from the tray |
| Send files | Select files, paste clipboard files or images, or share them to TailNova from another app | Copy files or folders and press the shortcut or select **Send clipboard**; you can also send files directly using `--send-files` |
| Choose recipients | Select online devices, remembered per account; multiple recipients for files and one for text | Choose each time or use the saved selection; toggle one or more online/offline devices on Home. |
| Receive text | Automatically receive text and write it to the system clipboard | Automatically receive text and write it to the system clipboard |
| Receive files | Automatically receive files even while locked | Automatically receive files even while locked |

Windows and Linux share a four-page desktop workspace: **Home** shows connection, this device, online and offline peers, remembered recipient switches, send mode, clipboard sending, progress, the receive folder and shortcut settings; **Network** manages network preferences; **Shares** uses one panel for the readable, copyable WebDAV address and local folders. Select a folder using the system picker, then enter its name and check its path and access notice directly in the same panel before selecting Start sharing. Rename also uses the inline form; Stop sharing is available directly on each row without a second confirmation or deleting local files; **Settings** contains account, app settings and updates. The send mode is saved and sits at the top of the device list: Choose each time (the default) always opens the online recipient picker; Use selected sends only to the enabled devices, prompting for a selection if none are enabled. Changing this option retains the device selection. Clipboard and file sending use the same mode. A single clipboard snapshot is sent to all selected recipients with independent progress and errors. Unavailable recipients are not replaced with unchecked devices or retried automatically. The sidebar collapses to icons in narrow windows. Use the sidebar to switch pages and the top button to refresh. The default desktop sending shortcut is `Ctrl+Shift+Space` and can be changed on Home. Clipboard images are sent as PNG files, and folders as ZIP files. Android preserves the exact path of a manually selected receive folder; Reset restores the `TailNova` subfolder of the system Downloads folder. The system file manager opens its native storage document URI, without relying on TailNova to enumerate shared storage. If a text submission loses its queue acknowledgement or final receipt, Android queries only the original task ID and never resends the body. Check the recipient before manually retrying an unconfirmed transfer. Android shows the current file, recipient, confirmed count and native Taildrop byte progress; preparation uses measured local bytes and unknown sizes are indeterminate. Cancel stops active file or text sending and skips remaining jobs. Already confirmed delivery is not recalled; unconfirmed content may already have arrived. File sending also shows the rate measured from native Taildrop byte updates. Confirmed sends close automatically. Choose Continue in background or leave the activity; a temporary foreground service continues sending, with progress and cancellation available from the Send page or notification. The service stops when the task ends. Force-stopping the app or system background restrictions may interrupt sending.

## Shared folders (Taildrive)

| Action | Android | Windows & Linux |
| --- | --- | --- |
| Share local folders | Sharing local folders is not supported | After initial authorization, select a local folder to share in **Shares** |
| Access folders on other devices | Copy the WebDAV link and access it using a WebDAV client such as Material Files | Copy the WebDAV address and mount it as a network drive yourself |

The WebDAV address is `http://100.100.100.100:8080/`, with no separate username or password required.

On Windows, the TailNova tray in the currently signed-in user's session starts the file-sharing service on demand, accessing folders with regular user privileges. Closing the main window or locking the screen does not interrupt sharing. Exiting the tray, signing out, or disconnecting the desktop session stops the file-sharing service. See the [desktop guide](../desktop/README.md#taildrive-共享文件夹) for details.

## Bypass rules

On Android, **Bypass rules** in the **Use network** group on the **Network** page opens the rule management page. Rules can match a destination IPv4 address/CIDR, TCP or UDP, destination ports, and an outgoing interface. You can also specify the local IPv4 subnet to which a rule applies, enable or disable individual rules, or pause all rules. On Windows and Linux, **Network → Bypass rules** supports up to 16 destination IPv4 addresses or CIDRs. When using the bundled core and an exit node, permitted matching traffic is returned to the system's local routing. If no exit node is in use, the rules are only saved. Desktop bypass rules do not support ports, domains, or specific applications. They cannot bypass the Tailnet, protected routes, or administrator-mandated exit nodes.

## Platform differences

| Feature | Android | Windows | Linux |
| --- | --- | --- | --- |
| Network connection | Uses the core provided by the root module; start, stop, or restart the daemon on the **System** page | Uses only the bundled TailNova core; the bundled service stops when the official service is active | Same as Windows |
| Default receive folder | `TailNova` subfolder of the system Downloads folder; can be changed in Settings | `TailNova` subfolder of Downloads; configurable on Home | `TailNova` subfolder of the system Downloads folder; configurable on Home |
| Background startup | The root module starts the background service at boot, without opening the APK | Enable **Start at boot** to start the tray receiver when the current user signs in to Windows | Enable **Start at boot** to start the background receiver when the current user signs in to the graphical desktop |
| App and core updates | Check for updates and update the module's tailscaled on the **System** page; the APK is installed with the module, or the matching APK can be installed manually | Check for app installer and bundled core updates separately in **Settings** | Same as Windows |

Desktop TailNova connects only to its bundled core, with an independent node identity. To avoid two VPNs competing for local networking, its bundled network service will refuse to start or stop itself when the official Tailscale service is active, regardless of service startup order. A stopped official service is not a conflict even if enabled for automatic startup. TailNova never takes over, starts, stops or modifies the official service. To use TailNova again, manually stop the official service and start TailNova: run `Stop-Service -Name Tailscale` then `Start-Service -Name TailNovaCore` in elevated PowerShell on Windows, or `sudo systemctl stop tailscaled.service` then `sudo systemctl start tailnova-core.service` on Linux. The installer handles service conflicts in the background; normal setup screens and package output do not display the service status or recovery commands. Once the app is open, Home offers independent buttons to copy the stop and start commands; they copy only, never execute. Windows conflict, network-rule, update and application prompts use the same native custom-drawn theme as the main window. Windows setup shows installation failures within the wizard. TailNova does not restart itself automatically after a conflict clears. Network interoperability, Taildrop, Taildrive and the administration console remain compatible with official Tailscale devices. Closing the main window does not stop the background receiver. Exiting TailNova from the tray stops desktop transfers, while the system network service runs independently.

All three platforms can choose or advertise an exit node, allow LAN access while using an exit node, advertise or accept subnet routes, accept Tailscale DNS, block incoming connections, open the admin and DNS consoles, and copy the device's IPv4/IPv6 addresses. On Android, the consoles and addresses are on the **System** page; on desktop, they are on the **Network** page. Android can also manage Tailscale SSH, wireless debugging (ADB), and the web client in **Settings**.

[Windows and Linux desktop guide](../desktop/README.md)

## Acknowledgments

- [tailscale/tailscale](https://github.com/tailscale/tailscale): the tailscaled client and core features such as Taildrop and Taildrive
- [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled): the foundation for the module design
- [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn): portions of the Android app and module code
- [zlib](https://zlib.net): ZIP/DEFLATE compression on Windows and Linux

## License

TailNova is released under the [BSD 3-Clause License](https://github.com/AISYLE5/TailNova/blob/main/LICENSE).
