#!/system/bin/sh

# DEBUG=1
[ -n "${DEBUG:-}" ] && {
	PS4="+ \${0##*/}:\${LINENO}: "
	set -e
	set -u
	set -x
	set
} || true

ts_language() {
	_ts_locale="$(getprop persist.sys.locale 2>/dev/null || true)"
	[ -n "$_ts_locale" ] || _ts_locale="$(getprop ro.product.locale 2>/dev/null || true)"
	TS_ZH=0
	case "$(printf '%s' "${_ts_locale%%,*}" | tr '[:upper:]_' '[:lower:]-')" in
		zh|zh-hans|zh-hans-*|zh-cn|zh-cn-*|zh-sg|zh-sg-*|zh-my|zh-my-*) TS_ZH=1 ;;
	esac
}
ts_language

install_msg() {
	if [ "$TS_ZH" = 1 ]; then ui_print "$2"; else ui_print "$1"; fi
}
install_fail() {
	if [ "$TS_ZH" = 1 ]; then abort "$2"; else abort "$1"; fi
}

# GitHub download helpers.
#
# These deliberately do NOT use api.github.com. The unauthenticated API allows
# only 60 requests/hour per IP, and module installs are exactly when that limit
# is most likely to be exhausted (everyone installing from the same CGNAT
# range). /releases/latest/download/<asset> is a plain 302 redirect with no
# rate limit.
GH_LATEST="https://github.com"

# The feed.
#
# It is a file in the repository, and it names the release the binaries are
# in. That release is a pre-release, and GitHub's /releases/latest/ never
# points at a pre-release: it points at the newest module zip instead,
# where the binaries are not. So the tag in the feed has to be used, and
# "latest" cannot.
#
# Asking for /releases/latest/download/latest.json fails for the same
# reason, which is why the feed is read from the repository itself.
GH_RAW="https://raw.githubusercontent.com"

# fetch_feed <repo> — the feed, as text.
#
# It is fetched once and kept. The version, the tag and the asset name all
# come out of it, and asking for it three times meant three chances for a
# hiccup on a small file to stop the install. A hiccup is worth a retry,
# but not three chances at it.
FEED_JSON=""
fetch_feed() {
	_REPO="$1"
	if [ -n "$FEED_JSON" ]; then
		printf '%s' "$FEED_JSON"
		return 0
	fi
	_i=0
	while [ $_i -lt 3 ]; do
		FEED_JSON="$(busybox wget --no-check-certificate --timeout=20 -qO- \
			"${GH_RAW}/${_REPO}/main/tailscale-latest.json" 2>/dev/null)"
		[ -n "$FEED_JSON" ] && break
		_i=$((_i + 1))
		sleep 2
	done
	printf '%s' "$FEED_JSON"
}

# fetch_latest_version <repo> — newest published Android build version.
fetch_latest_version() {
	_REPO="$1"
	fetch_feed "$_REPO" |
		grep -oE '"version"[[:space:]]*:[[:space:]]*"[^"]+"' |
		cut -d'"' -f4 |
		head -1
}

# fetch_bin_tag <repo> — the release the binaries are in.
fetch_bin_tag() {
	_REPO="$1"
	fetch_feed "$_REPO" |
		grep -oE '"tag"[[:space:]]*:[[:space:]]*"[^"]+"' |
		cut -d'"' -f4 |
		head -1
}

# fetch_asset_name <repo> <arch> — the name of the asset for an arch.
fetch_asset_name() {
	_REPO="$1"
	_ARCH="$2"
	fetch_feed "$_REPO" |
		tr '{}[],' '\n\n\n\n' |
		grep -E "\"$_ARCH\"[[:space:]]*:" |
		head -1 |
		sed 's/.*:[[:space:]]*"//; s/".*//'
}

# gh_download <repo> <filename> [tag] — fetch a named asset.
#
# The tag is the release the asset is in. Without it the asset is looked
# for in the newest release, which is right for a repository that does not
# use pre-releases and wrong for one that does.
gh_download() {
	_REPO="$1"
	_FILENAME="$2"
	_TAG="${3:-}"
	if [ -n "$_TAG" ]; then
		_URL="${GH_LATEST}/${_REPO}/releases/download/${_TAG}/${_FILENAME}"
	else
		_URL="${GH_LATEST}/${_REPO}/releases/latest/download/${_FILENAME}"
	fi
	install_msg "- Downloading $_FILENAME..." "- 正在下载 $_FILENAME…"
	# Twice, because a binary that is a few megabytes over a phone's
	# network is worth a second try before giving up on the install.
	_ok=0
	_i=0
	while [ $_i -lt 2 ]; do
		if busybox wget --no-check-certificate --timeout=100 -qO "$TMPDIR/$_FILENAME" "$_URL"; then
			_ok=1
			break
		fi
		_i=$((_i + 1))
		sleep 3
	done
	if [ "$_ok" != "1" ]; then
		install_msg "! Download failed: $_URL" "! 下载失败：$_URL"
		return 1
	fi
	if [ ! -s "$TMPDIR/$_FILENAME" ]; then
		install_msg "! Downloaded file was empty: $_URL" "! 下载的文件为空：$_URL"
		return 1
	fi
	FILENAME="$_FILENAME"
}

# shellcheck disable=SC2034
SKIPUNZIP=1
# shellcheck disable=SC2034
SKIPMOUNT=false

if [ "$BOOTMODE" != true ]; then
	install_msg "! Please install in Magisk Manager or KernelSU Manager" "! 请在 Magisk 或 KernelSU 管理器中安装"
	install_msg "! Install from recovery is NOT supported" "! 不支持在恢复模式下安装"
	abort "-----------------------------------------------------------"
elif [ "$KSU" = true ] && [ "$KSU_VER_CODE" -lt 10670 ]; then
	install_fail "error: Please update your KernelSU and KernelSU Manager" "错误：请更新 KernelSU 及其管理器"
fi

SERVICE_DIR="/data/adb/service.d"

  # Release repo that hosts the Android tailscaled builds.
  #
  # These are built from upstream Tailscale with the Android port applied
  # (see tools/daemon/ in this repo), so a fresh install gets a current binary
  # instead of whatever the upstream module happened to bundle when it was
  # released.
  #
  # They used to be published in a second repository, paras-moharle/
  # tailscale-android-cli, which has been archived: this repository's own
  # workflow builds them now, and publishes them here as a pre-release.
  # The old name 404s, which is what stopped the small zip from installing.
  #
  # The on-device updater reads tailscale-latest.json, whose "repo" field
  # names this repository, so the installer and the updater fetch the same
  # byte-identical binary.

TS_BIN_REPO="AISYLE5/tailscaled-reborn"

TS_DIR="/data/adb/tailscale"
TS_BIN_DIR="$TS_DIR/bin"
TS_SCRIPTS_DIR="$TS_DIR/scripts"

case $ARCH in
arm) F_ARCH="armv7a" ;;
arm64) F_ARCH="aarch64" ;;
*)
	install_msg "Unsupported architecture: $ARCH" "不支持的架构：$ARCH"
	abort
	;;
esac
install_msg "- Detected architecture: $ARCH" "- 检测到架构：$ARCH"

if [ -d "$TS_DIR" ]; then
	[ -f "$TS_DIR/tmp/tailscaled.state" ] && mv -f "$TS_DIR/tmp/tailscaled.state" "$TS_DIR/tailscaled.state"
	install_msg "- Backup old files" "- 正在备份旧文件"
	PROP_FILE="$(echo "$MODPATH" | sed 's/_update//')/module.prop"
	[ ! -f "$PROP_FILE" ] && PROP_FILE="$MODPATH/module.prop"
	versionCode=$(grep '^versionCode=' "$PROP_FILE" | cut -d= -f2)
	# shellcheck disable=SC2154
	rm -rf "$TS_DIR/backups/$versionCode/" && mkdir -p "$TS_DIR/backups/$versionCode/"
	# Everything a new version replaces is set aside, so a flash does not
	# leave a half-written file behind. State that belongs to the user is
	# not replaced: it survives the flash in place.
	for p in "$TS_DIR"/*; do
		case "$(basename "$p")" in
		ssh | certs | tbclip3 | backups | tailscaled.state | bypass.conf) ;;
		*)
			mv -f -- "$p" "$TS_DIR/backups/$versionCode/"
			;;
		esac
	done
fi

mkdir -p "$TS_BIN_DIR"
unzip -qqjo "$ZIPFILE" "tailscale/bin/*-$ARCH" -d "$TS_BIN_DIR" 2>/dev/null || true
for f in "$TS_BIN_DIR"/*-"$ARCH"; do
	[ -f "$f" ] && mv "$f" "${f%-"$ARCH"}"
done

[ -s "$TS_BIN_DIR/tbclip3" ] || install_fail "Missing tbclip3" "缺少剪贴板会话组件"
[ -s "$TS_BIN_DIR/ts-bypass" ] || install_fail "Missing ts-bypass" "缺少流量绕行组件"
if [ ! -f "$TS_BIN_DIR/tailscaled" ] || [ ! -f "$TS_BIN_DIR/jq" ]; then
	FEED_JSON="$(fetch_feed "$TS_BIN_REPO")"
	_FEED_REPO="$(printf '%s' "$FEED_JSON" |
		grep -oE '"repo"[[:space:]]*:[[:space:]]*"[^"]+"' | cut -d'"' -f4 | head -1)"
	[ "$(printf '%s' "$_FEED_REPO" | tr '[:upper:]' '[:lower:]')" = "$(printf '%s' "$TS_BIN_REPO" | tr '[:upper:]' '[:lower:]')" ] ||
		install_fail "Missing or invalid release feed for $TS_BIN_REPO. Use the full ZIP." "此仓库的发布清单未就绪，请使用完整包。"
	TS_BIN_TAG="$(fetch_bin_tag "$TS_BIN_REPO")"
	[ -n "$TS_BIN_TAG" ] ||
		install_fail "The release feed does not name a release. Use the full ZIP." "发布清单未指定版本，请使用完整包。"
fi
[ -f "$TS_BIN_DIR/tailscaled" ] || {
	TS_LATEST_VER="$(fetch_latest_version "$TS_BIN_REPO")"
	TS_ASSET="$(fetch_asset_name "$TS_BIN_REPO" "$ARCH")"
	if [ -z "$TS_LATEST_VER" ] || [ -z "$TS_ASSET" ]; then
		install_msg "! Could not read the release feed for $TS_BIN_REPO" "! 无法读取 $TS_BIN_REPO 的发布清单"
		ui_print "!   $GH_RAW/$TS_BIN_REPO/main/tailscale-latest.json"
		install_msg "! Install the -full.zip instead if you are offline or rate limited." "! 离线或请求受限时，请安装 -full.zip 完整包。"
		install_fail "error: Unable to determine the latest tailscaled version." "错误：无法确定最新的 tailscaled 版本。"
	fi
	if [ -z "$TS_BIN_TAG" ]; then
		install_msg "! The release feed does not say which release the binaries are" "! 发布清单未指定二进制文件所属的版本。"
		install_msg "! in, and 'latest' cannot be used: they are in a pre-release." "! 文件位于预发布版本中，无法使用 latest 链接。"
		install_fail "error: Unable to determine where the tailscaled binaries are." "错误：无法确定 tailscaled 下载位置。"
	fi
	install_msg "- Latest published tailscaled: $TS_LATEST_VER (${TS_BIN_TAG})" "- 最新发布的 tailscaled：$TS_LATEST_VER (${TS_BIN_TAG})"
	gh_download "$TS_BIN_REPO" "$TS_ASSET" "$TS_BIN_TAG" ||
		install_fail "error: Unable to download tailscaled ${TS_LATEST_VER} (${ARCH})." "错误：无法下载 tailscaled ${TS_LATEST_VER} (${ARCH})。"
	tar -xzf "$TMPDIR/$FILENAME" -C "$TS_BIN_DIR" || install_fail "error: Unable extract archive." "错误：无法解压文件。"
	chmod 0755 "$TS_BIN_DIR/tailscaled"
}

# Fail early and loudly rather than shipping a module that cannot run: a binary
# that does not execute here will not execute on the device either.
if [ -f "$TS_BIN_DIR/tailscaled" ]; then
	chmod 0755 "$TS_BIN_DIR/tailscaled"
	if ! "$TS_BIN_DIR/tailscaled" --version >/dev/null 2>&1; then
		install_msg "! Downloaded tailscaled will not run on this device." "! 下载的 tailscaled 无法在本机运行。"
		install_msg "! Check that your kernel supports the required syscalls." "! 请检查内核是否支持所需的系统调用。"
		install_fail "error: unusable tailscaled binary." "错误：tailscaled 无法运行。"
	fi
	ui_print "- tailscaled: $("$TS_BIN_DIR/tailscaled" --version 2>/dev/null | head -1)"
else
	install_fail "error: tailscaled binary missing after download." "错误：下载后未找到 tailscaled。"
fi

[ -f "$TS_BIN_DIR/jq" ] || {
	# jq is required by tailscaled.api and tailscaled.update.
	# Upstream only publishes a working aarch64 build; the armv7a asset it
	# lists 404s, so say so plainly instead of failing with a cryptic error.
	if [ "$ARCH" = "arm" ]; then
		install_msg "! jq has no working 32-bit ARM Android build upstream." "! jq 上游未提供可用的 32 位 ARM Android 版本。"
		install_msg "! This module therefore supports arm64 devices only." "! 本模块仅支持 arm64 设备。"
		install_msg "! (32-bit Android is below 0.5% of active devices.)" "! 32 位 Android 设备占活跃设备的比例不足 0.5%。"
		install_fail "error: unsupported architecture arm." "错误：不支持 32 位 ARM。"
	fi
	# The asset is named for the architecture upstream publishes it for:
	# aarch64 and armv7a, not arm64 and arm. Asking for the wrong name
	# gives a 404 with nothing to say about it.
	if [ "$ARCH" = "arm" ]; then
		_JQ_ASSET="jq-armv7a-linux-androideabi"
	else
		_JQ_ASSET="jq-aarch64-linux-android"
	fi
	gh_download "$TS_BIN_REPO" "$_JQ_ASSET" "$TS_BIN_TAG" ||
		install_fail "error: Unable to download jq." "错误：无法下载 jq。"
	mv -f "$TMPDIR/$FILENAME" "$TS_BIN_DIR/jq" || install_fail "error: Unable to move file." "错误：无法移动文件。"
	chmod 0755 "$TS_BIN_DIR/jq"
}

install_msg "- Extracting files..." "- 正在解压文件…"
unzip -qqo "$ZIPFILE" -x 'META-INF/*' 'tailscale/*' -d "$MODPATH"

if [ "$TS_ZH" = 1 ]; then
	sed -i 's/^description=.*/description=在已获取 Root 权限的手机上运行 Tailscale 守护进程，支持通过应用发送文件和桌面集成。/' "$MODPATH/module.prop"
fi

mkdir -p "$TS_DIR" "$TS_SCRIPTS_DIR" "$SERVICE_DIR" "$MODPATH/system/bin/"
unzip -qqjo "$ZIPFILE" 'tailscale/scripts/*' -d "$TS_SCRIPTS_DIR"
unzip -qqjo "$ZIPFILE" 'tailscale/settings.sh' -d "$TS_DIR"
mkdir -p "$TS_DIR/clipboard"
# Extract under a temporary name in the same private directory; the running
# module never sees a partial dex during an update.
unzip -p "$ZIPFILE" 'tailscale/clipboard/bridge.dex' > "$TS_DIR/clipboard/bridge.dex.new" ||
	install_fail "Missing clipboard engine" "缺少剪贴板后台组件"
[ -s "$TS_DIR/clipboard/bridge.dex.new" ] ||
	install_fail "Empty clipboard engine" "剪贴板后台组件为空"
set_perm "$TS_DIR/clipboard" 0 0 0700
set_perm "$TS_DIR/clipboard/bridge.dex.new" 0 0 0400
mv -f "$TS_DIR/clipboard/bridge.dex.new" "$TS_DIR/clipboard/bridge.dex"

ln -sf "$TS_BIN_DIR/tailscaled" "$TS_BIN_DIR/tailscale"
ln -sf "$TS_BIN_DIR/"* "$MODPATH/system/bin/"

ln -sf "$TS_SCRIPTS_DIR/tailscaled.service" "$MODPATH/system/bin/"
ln -sf "$TS_SCRIPTS_DIR/tailscaled.update" "$MODPATH/system/bin/"

install_msg "- Setting permissions" "- 正在设置权限"
set_perm_recursive "$TS_BIN_DIR/" 0 0 0755 0755 "u:object_r:system_file:s0"
set_perm_recursive "$TS_SCRIPTS_DIR/" 0 0 0755 0755 "u:object_r:system_file:s0"
set_perm_recursive "$MODPATH/system/bin/" 0 0 0755 0755 "u:object_r:system_file:s0"
set_perm "$MODPATH/service.sh" 0 0 0755 "u:object_r:system_file:s0"

# uninstall.sh must be executable or the module manager cannot run it.
# KernelSU executes it directly rather than through `sh`, so a non-executable
# uninstall.sh fails with permission denied -- and the module is removed while
# everything it installed, including the app, stays behind.
set_perm "$MODPATH/uninstall.sh" 0 0 0755 "u:object_r:system_file:s0"

# The boot script stays inside the module directory.
#
# It used to be moved into /data/adb/service.d -- KernelSU's "general scripts"
# directory -- so the manager app could switch the service on and off. That
# turned out to be a trap, and it cost a phone its Tailscale for a day.
#
# The manager's toggle works by truncating the script to zero bytes and
# removing its execute permission. A script in that state is skipped at boot
# with a single line in the log that nobody reads:
#
#   ksud::module: /data/adb/service.d/tailscaled_service.sh is not executable, skip
#
# The phone then came up with no daemon and no complaint anywhere. The only
# symptom was the app reporting that the local socket was refused, which reads
# like a broken module rather than a boot script that was switched off.
#
# KernelSU and Magisk both run a module's own service.sh at boot -- the boot
# log shows it executing service.sh for every module that has one -- so
# keeping the script here is both safer and simpler.
install_msg "- Keeping the boot script inside the module." "- 开机脚本将保留在模块内。"

# Remove a general script left behind by an earlier install. It is a copy of
# what used to live here, and while it is still executable it would start a
# second daemon alongside the module's own.
if [ -f "$SERVICE_DIR/tailscaled_service.sh" ]; then
	rm -f "$SERVICE_DIR/tailscaled_service.sh" 2>/dev/null || true
	install_msg "- Removed the old general script (it would start a second daemon)." "- 已清理旧的通用脚本，避免重复启动守护进程。"
fi

# The boot script is the only thing that starts the daemon when the phone
# boots, so a missing or non-executable copy means a phone with no Tailscale
# and no way to tell why. Check it here, where someone is still watching,
# rather than finding out at the next reboot.
if [ ! -s "$MODPATH/service.sh" ]; then
	install_fail "error: the boot script did not install correctly." "错误：开机脚本未正确安装。"
fi
if [ ! -x "$MODPATH/service.sh" ]; then
	set_perm "$MODPATH/service.sh" 0 0 0755 "u:object_r:system_file:s0"
fi
if [ ! -x "$MODPATH/service.sh" ]; then
	install_fail "error: the boot script is not executable." "错误：开机脚本不可执行。"
fi

# The module directory is named after the id in module.prop, so the scripts
# cannot know it in advance. Write it down for them: hardcoding it meant that
# a build installed under a different id could not find its own module.prop,
# and the version read as empty.
# The path the module will LIVE at, not $MODPATH.
#
# The manager unpacks a module into modules_update/<id> and moves it to
# modules/<id> only after the install has finished, so $MODPATH is a
# temporary path. Writing that down left every later read of module.prop
# pointing at a directory that no longer existed, and under `set -e` that
# took the boot script down with it -- so the daemon, the receiver and the
# supervisor silently failed to start.
_ts_id="$(sed -n 's/^id=//p' "$MODPATH/module.prop" 2>/dev/null | head -1)"
[ -n "$_ts_id" ] || _ts_id="paras-tailscaled"
echo "/data/adb/modules/${_ts_id}" > "$TS_DIR/module-dir" 2>/dev/null || true

install_msg "- Installing the TailBridge app..." "- 正在安装 TailBridge…"
# The companion app is the only interface this fork ships: it provides Taildrop
# (there is no other way to send a file, because this module deliberately leaves
# the Android VPN slot free so the Play Store app cannot take it) plus every
# setting known to take effect. A failed install must not abort the module --
# the daemon is the part people cannot do without.
APP_APK="$TS_DIR/app/TailBridge.apk"
mkdir -p "${TS_DIR}/app"
unzip -qqjo "$ZIPFILE" 'app/TailBridge.apk' -d "${TS_DIR}/app" 2>/dev/null || true
if [ -f "$APP_APK" ]; then
	set_perm "$APP_APK" 0 0 0644
	if pm install -r -g "$APP_APK" >/dev/null 2>&1; then
		install_msg "  TailBridge installed." "  已安装 TailBridge。"
	elif pm install -r -g -d "$APP_APK" >/dev/null 2>&1; then
		# Downgrading: the new build has a lower version code than the one
		# installed, and Android refuses that without -d.
		install_msg "  TailBridge installed (downgraded)." "  已降级安装 TailBridge。"
	else
		# A different signature cannot replace the app without losing its private data.
		install_msg "! TailBridge install failed. Any existing app was kept." "! TailBridge 安装失败。若已安装旧版，旧版已保留。"
		install_msg "  If signatures differ, back up settings, then manually uninstall only TailBridge." "  若签名冲突，请先备份设置，再手动卸载旧版 TailBridge。"
		install_msg "  This clears the local DNS token and app preferences. Then install with:" "  卸载应用会清除本地 DNS 令牌和应用偏好。之后可执行以下命令安装："
		ui_print "    pm install -r $APP_APK"
	fi
else
	install_msg "  APK missing from this package." "  安装包中缺少 APK。"
fi
ui_print ""
install_msg "  AFTER REBOOT: open TailBridge and grant it root permission --" "  重启后请打开 TailBridge 并授予 Root 权限。"
install_msg "  KernelSU Manager -> Superuser -> TailBridge -> allow." "  KernelSU 管理器 → 超级用户 → TailBridge → 允许。"
install_msg "  Without it TailBridge cannot reach the daemon and will say so." "  未授权时 TailBridge 无法连接守护进程。"

install_msg "- Starting service in background." "- 正在后台启动服务。"
${TS_SCRIPTS_DIR}/start.sh postinstall 2>&1 &
if [ ! -f "/system/bin/tailscale" ] || ! cmp --silent "/system/bin/tailscale" "$MODPATH/system/bin/tailscale"; then
	install_msg "- Link file to /dev/." "- 正在创建指向 /dev/ 的链接。"
	ln -sf "$TS_SCRIPTS_DIR/tailscaled.service" /dev/tailscaled.service
	ln -sf "$TS_BIN_DIR/tailscaled" /dev/tailscaled
	ln -sf "$TS_BIN_DIR/tailscaled" /dev/tailscale
	ui_print "-----------------------------------------------------------"
	install_msg " Instructions       " " 使用说明"
	ui_print "-----------------------------------------------------------"
	install_msg "- If you not reboot, execute with /dev/tailscale or /dev/tailscaled.service." "- 重启前请使用 /dev/tailscale 或 /dev/tailscaled.service。"
	install_msg "- After reboot, you can use tailscale and tailscaled.service directly." "- 重启后可直接使用 tailscale 和 tailscaled.service。"
	if [ ! -f "$TS_DIR/tailscaled.state" ]; then
		install_msg "- Quickstart to new user :" "- 新用户快速入门："
		ui_print "  su -c '/dev/tailscale login'"
		ui_print "  su -c '/dev/tailscaled.service status'"
		install_msg "- Read the README.md" "- 请阅读 README_zh.md"
	else
		install_msg "- Tailscaled service manager :" "- 管理 tailscaled 服务："
		ui_print "  su -c '/dev/tailscaled.service'"
	fi
else
	if [ ! -f "$TS_DIR/tailscaled.state" ]; then
		install_msg "- Quickstart to login :" "- 快速登录："
		ui_print "  su -c 'tailscale login'"
		ui_print "  su -c 'tailscaled.service status'"
		install_msg "- Read the README.md" "- 请阅读 README_zh.md"
	else
		install_msg "- Tailscaled service manager :" "- 管理 tailscaled 服务："
		ui_print "  su -c 'tailscaled.service'"
	fi
fi
[ -n "${DEBUG:-}" ] && { set +ue; } || true
