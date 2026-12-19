# Tailscaled Reborn

English | [简体中文](../README.md)

<!-- Keep this README in sync with ../README.md. -->

Tailscaled Reborn runs the Tailscale daemon on rooted Android. The module installs and supervises the daemon; the bundled TailBridge app manages it and sends or receives files and text. TailBridge uses your existing Tailscale account and does not require Google Play Services. The app and module messages support English and Simplified Chinese. Upstream commands, logs, and some external errors remain in their original language.

**Supported platforms:** rooted Android and the Windows desktop helper. The repository retains the Linux desktop scripts inherited from upstream, but this fork does not currently maintain or support Linux desktop integration.

## This fork and its upstreams

| Project | What it provides |
| --- | --- |
| [AISYLE5/tailscaled-reborn](https://github.com/AISYLE5/tailscaled-reborn) | This independently maintained fork. [Module ZIPs, TailBridge, and Android daemon releases](https://github.com/AISYLE5/tailscaled-reborn/releases) are published here. Root managers read the [module update feed](https://raw.githubusercontent.com/AISYLE5/tailscaled-reborn/main/update.json); the slim installer and daemon updater use the [Android daemon feed](https://raw.githubusercontent.com/AISYLE5/tailscaled-reborn/main/tailscale-latest.json). This fork adds Simplified Chinese localization, Windows clipboard integration, and port-based bypass rules. |
| [paras-moharle/tailscaled-reborn](https://github.com/paras-moharle/tailscaled-reborn) | The direct upstream project, retained for source history and for merging changes. It is not the default download or update host for this fork. |
| [tailscale/tailscale](https://github.com/tailscale/tailscale) | The official Tailscale source. The Android port applies patches to that source when building the daemon. |

**Module and daemon updates are separate.** Flash a new ZIP to update the module and TailBridge. Use **System → Check for updates** to update just the daemon. A daemon update runs a health check and attempts rollback if the new binary does not start.

## Install and upgrade

- **Requirements:** Android 8.0 or later, an arm64 device, and Magisk or KernelSU (version code 10670 or later for KernelSU). 32-bit devices are not supported. Installing the APK alone does not install the daemon.
- **Package:** Download a `-full.zip` from [this fork’s releases](https://github.com/AISYLE5/tailscaled-reborn/releases), or use the ZIP in `dist/` if building locally. The full ZIP includes TailBridge, `tailscaled`, and `jq` for offline installation. The slim ZIP downloads the daemon and `jq` from this fork during setup. Online installation and daemon updates require curl with HTTPS certificate verification and matching SHA256SUMS entries. Use the full ZIP if the corresponding Android prerelease is not available yet or the phone cannot reach it.

1. In Magisk or KernelSU, open **Modules → Install from storage**, select the ZIP, and reboot. Do not flash it from recovery.
2. Open **TailBridge** and grant root access. On Android 13 or later, allow notifications if you want alerts for incoming files.
3. Go to **System → Run tailscaled**, then select **Sign in** and finish authentication in the browser.

**Upgrading:** Flash over the old module. Your custom receive folder is preserved. Download/Taildrop is reserved for incoming transfers. Uninstalling the module can remove your daemon login. If you are switching from the upstream project or a separately signed build, Android may refuse to replace the installed TailBridge. The installer keeps the existing app in that case. Before removing just the app, note your receive folder and preferences. Removing the app deletes its local settings. The replacement APK is at `app/TailBridge.apk` inside the ZIP.

## Use TailBridge

- **Send:** Select one or more devices and send files, or share a file from another Android app. The transfer dialog reports progress and delivery results.
- **DNS:** In Settings, **Open DNS settings in console** opens the Tailscale admin console in your browser. TailBridge no longer needs an API token for DNS.
- **Settings:** Manage route acceptance, shields up, Tailscale SSH, and the web client. Themes include system colors and an optional pure-black mode.
- **System:** Start, stop, or restart the daemon; check the device address, relay, and supervisor; sign in or out; or update and roll back the daemon. The supervisor restarts the daemon and Taildrop receiver if they stop unexpectedly. Long-press the version at the top of the app to see the log.

### Files and clipboard on Android and Windows

- [TailBridge](../desktop/windows/Native/README.md) is a single native Windows x64 executable. Open `TailBridge.exe` and choose **Install** to switch receivers while keeping your shortcut and default phone. Drops and shortcut sends share one FIFO queue.
- **Receive on Android:** Incoming Taildrop files go to `Download/Tailscale` by default. Change or open it under **System → Receive folder**. A notification lets you open the file or folder.
- **Send text from Android:** In **Send**, select an online Windows PC, paste or type text, then tap **Send text**. The Windows helper writes incoming text to the clipboard without a notification; it reads your clipboard only when you explicitly send from it.
- **Send from Windows:** In TailBridge for Windows, select **Install plugin**. Send copied text, images, files or folders with the customizable global shortcut **Ctrl+Shift+C**, or drop files, folders or selected text on the official Tailscale tray icon. The shortcut reads only the clipboard and sends directly to an online **Default send device**, with no preview or confirmation. If no default is set or it is unavailable, the shortcut does not send or ask for another device. It does not read the active selection or change the clipboard. The settings button and tray drag-and-drop retain their existing behavior. Screenshots are sent as PNG files and each folder as a ZIP archive. Update both ends together. See the [Windows clipboard setup and privacy notes](../desktop/windows/Native/README.md) and the [separate PowerShell file-transfer utilities](../desktop/windows/scripts/README.md).

**Clipboard in the background:** The Android root module receives Windows text and writes it to the active owner's clipboard, including while locked after the first unlock since boot, even if the TailBridge APK is force-stopped. To send from Android, still use TailBridge; once the app confirms the text is queued, the module can finish without it. Writes replace the current clipboard immediately. To refresh keyboard history after unlock, the root process holds the latest locked write in memory for up to 120 seconds. It writes it once more only if the original marker and authorization still match. Jobs and session keys live only in memory. Explicit [TBCLIP3 pairing](TBCLIP3.md) stores device credentials locally and restricts text transfer to that peer. Unpaired installations retain TBCLIP2.

### Custom traffic bypass

Open **Bypass → Add rule**. Set a destination, outbound interface, optional local IPv4 subnet, protocol, and destination ports. **Save and apply** updates the rules immediately. Rules can be edited, disabled, or deleted individually; the master switch pauses all rules without losing their individual settings. Use a matching module and app version.

The configuration is stored in `/data/adb/tailscale/bypass.conf`. `paused` on the first line suspends all rules, `off ` at the start of a rule disables that rule, and existing unmarked rules are enabled. Examples:

```text
100.100.100.100/32 wlan0@10.252.0.0/15 tcp 80,443,801
192.168.1.0/24 wlan0 tcp 443
100.80.0.0/16 tun0 udp 5353
```

- The `@` suffix matches the local address range on that interface, not a Wi-Fi name. Replace the interface and range with your own. Matching traffic leaves the Tailscale tunnel; use this only on trusted networks. [Quad100](https://tailscale.com/docs/reference/quad100) DNS on TCP/UDP port 53 remains reserved. In the first example, port 80 reaches the campus portal instead of the local management page.
- Only locally initiated IPv4 TCP/UDP traffic is supported. The config is limited to 4096 bytes and 32 port selectors. Destinations may not overlap for the same protocol and port. The kernel must support port-based policy routing and Android must provide a usable routing table for the selected interface. Other VPN restrictions still apply.
- When the interface goes down or its address stops matching, the rule becomes inactive without losing its configuration. The supervisor reconciles rules about every 30 seconds; to refresh immediately, save the rule again. Run the following as root to inspect the configuration and installed rules:

```sh
/data/adb/tailscale/bin/ts-bypass show
```

Some Android builds omit ports from `ip rule`. For destinations that overlap with Tailscale’s address range, check the actual connection and the `tb-bypass-v1` counters in `iptables -nvxL ts-input`.

### Connectivity and health

Active peers show direct, DERP or peer relay paths. System shows actual IPv4 and IPv6 UDP ports. The daemon requests 41641 by default and falls back to automatic binding if occupied. To override it, write a decimal port to /data/adb/tailscale/udp.port as root and restart the daemon. Use 0 for automatic binding. Module upgrades preserve this file.

The supervisor checks processes and interface addresses every 30 seconds. It checks LocalAPI, tailscale0 and table 52 routes and rules for address families with online peers every 90 seconds, on address changes, and every 30 seconds during faults. Three consecutive failures trigger a restart attempt followed by a cooldown of about ten minutes. Offline and login states do not trigger this recovery.

Files and clipboard messages share a directory observer. A compatibility pull and sweep runs every 45 seconds by default. System → Local diagnostics checks health, receiver mode, clipboard process and configuration on demand without external probes.

Optional root configuration in `/data/adb/tailscale/runtime.conf` survives upgrades. Use mode 0600 and reboot to apply across processes. Use one unquoted key=value per line without spaces. Invalid entries are ignored. Defaults follow in order of sweep interval (1–60 seconds), health interval (1–4 cycles of 30 seconds), automatic updates (true or false) and update interval (1–168 hours).

```ini
TS_RECEIVE_INTERVAL=45
TS_HEALTH_CYCLES=3
TS_UPDATE_AUTO=true
TS_UPDATE_INTERVAL_HOURS=24
```

The updater uses the same repository feed for checks and installation. An unpublished feed stops retries. Manual rollback requires a previous daemon backup.

### Wireless debugging

**System → Wireless debugging** enables ADB over TCP port 5555. First enable USB debugging in Android’s developer options, then run the `adb connect` command shown in TailBridge. Anyone who can reach the port and has an authorized ADB key can control the phone. The port stays open after disconnecting and after rebooting, so turn it off in TailBridge when you are finished.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| TailBridge says root is missing, or the daemon will not start | Grant root in the manager, check that the module is enabled, and reboot if you just flashed it. Run the status and log commands below. |
| The module description says the receiver is down | The daemon is running, but nothing is collecting files. The supervisor will try to restart the receiver on its next pass. |
| Sending reports success but no file arrives | Check the destination and receive folder. On Android, see `/data/adb/tailscale/run/runs.log`. |

Run these commands in a root shell on Android:

```sh
/data/adb/tailscale/scripts/tailscaled.service status
/data/adb/tailscale/scripts/tailscaled.service log daemon
/data/adb/tailscale/scripts/tailscaled.update status
```

See [known issues](ISSUES.md) and the [changelog](CHANGELOG.md).

## Build from source

See the [development guide](DEVELOPMENT.md) for the repository layout and test commands. Run the commands below from the repository root.

The checked-in release workflow uses Ubuntu as a build host. This is separate from Linux desktop support.

### Package locally on Windows

After installing the Windows build dependencies, run this from the repository root in PowerShell:

```powershell
.\tools\windows\package.cmd android
```

It signs the APK and creates the slim and full module ZIPs without WSL. The script is included in a fresh clone, but the local SDKs, cached binaries, and signing key are not. See the [Windows packaging guide](../tools/windows/README.md) for setup.

### Package the module with a prebuilt daemon on Linux

Use Linux with Bash, Go 1.22 or later for the [bypass helper](../android/bypass/go.mod), JDK 17, Android SDK Platform 34 and Build Tools 34.0.0, plus `zip` and `unzip`. Set `ANDROID_SDK_ROOT` to your Android SDK. The APK uses Android SDK tools directly, without Gradle.

1. Get the arm64 archive from the tag named in [this fork’s Android daemon feed](https://raw.githubusercontent.com/AISYLE5/tailscaled-reborn/main/tailscale-latest.json). Verify its SHA-256 against the release checksums and extract `tailscaled` to `build/seed-bin/tailscaled-arm64`.
2. Verify `jq-aarch64-linux-android` from the same Android prerelease and save it as `build/seed-bin/jq-arm64`.
3. Run:

```sh
./tools/build-module.sh --full
```

The packaging script rebuilds TailBridge and checks that its version matches [`module.prop`](../android/module/module.prop). It writes ZIPs to `dist/` and the APK to `android/app/build/TailBridge.apk`. Keep the same signing key for upgrades: back up `android/app/keystore/tailbridge.jks` for local builds and configure `TAILBRIDGE_KEYSTORE_B64` in GitHub Actions for releases. Never commit the key.

### Rebuild the Android daemon from Tailscale source

Use the Go version required by the Tailscale tag you select. [`tools/daemon/go.mod`](../tools/daemon/go.mod) records the daemon CI toolchain separately from the module packager. Set `TAILSCALE_TAG` to the official source tag you want and run:

```sh
./tools/daemon/build-binaries.sh "$TAILSCALE_TAG"
```

The script applies the [Android port](../tools/daemon/) to the upstream source and writes an arm64 archive and checksums in `dist/`. The arm64 build does not require an Android NDK. Use the resulting `tailscaled` in place of the prebuilt copy when packaging.

## Credits and license

Thanks to [paras-moharle/Tailscaled Reborn](https://github.com/paras-moharle/tailscaled-reborn), [anasfanani/Magisk-Tailscaled](https://github.com/anasfanani/Magisk-Tailscaled), [kxxt](https://github.com/kxxt) for the Android port, and [the Tailscale project](https://github.com/tailscale/tailscale). Also thanks to the maintainers of Magisk and libsu, KernelSU, jq, and the [Outfit font](../android/app/OFL-Outfit.txt).

This independent project is not affiliated with Tailscale Inc. Tailscale is a trademark of Tailscale Inc. The project uses the [BSD 3-Clause License](../LICENSE); see [third-party notices](THIRD-PARTY-NOTICES.md) for bundled components.
