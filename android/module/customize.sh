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

# Verify all online dependencies before touching the installed module.
prepare_binaries() {
	local feed tag repo asset base
	[ -s "$stage/tb-guard" ] && [ -s "$stage/ts-bypass" ] || return 1
	if [ ! -s "$stage/tailscaled" ] || [ ! -s "$stage/jq" ]; then
		unzip -p "$ZIPFILE" tailscale/scripts/release.sh > "$stage/release.sh" || return 1
		. "$stage/release.sh" || return 1
		feed="$(ts_fetch "https://raw.githubusercontent.com/$TS_BIN_REPO/main/tailscale-latest.json")" || return 1
		repo="$(printf '%s' "$feed" | grep -oE '"repo"[[:space:]]*:[[:space:]]*"[^"]+"' | cut -d'"' -f4)"
		[ "$(echo "$repo" | tr A-Z a-z)" = "$(echo "$TS_BIN_REPO" | tr A-Z a-z)" ] || return 1
		tag="$(printf '%s' "$feed" | grep -oE '"tag"[[:space:]]*:[[:space:]]*"[^"]+"' | cut -d'"' -f4)"
		case "$tag" in ''|.*|*[!a-zA-Z0-9_.-]*) return 1 ;; esac
		base="https://github.com/$TS_BIN_REPO/releases/download/$tag"
		if [ ! -s "$stage/tailscaled" ]; then
			asset="$(printf '%s' "$feed" | grep -oE '"arm64"[[:space:]]*:[[:space:]]*"[^"]+"' | cut -d'"' -f4)"
			verified_asset "$base" "$asset" "$stage/bin.tgz" || return 1
			tar -xzf "$stage/bin.tgz" -C "$stage" tailscaled || return 1
		fi
		if [ ! -s "$stage/jq" ]; then
			verified_asset "$base" jq-aarch64-linux-android "$stage/jq" || return 1
		fi
	fi
	chmod 0755 "$stage/tailscaled" "$stage/jq" || return 1
	"$stage/tailscaled" --version >/dev/null && "$stage/jq" --version >/dev/null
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

TS_BIN_REPO="AISYLE5/tailscaled-reborn"

TS_DIR="/data/adb/tailscale"
TS_BIN_DIR="$TS_DIR/bin"
TS_SCRIPTS_DIR="$TS_DIR/scripts"

[ "$ARCH" = arm64 ] || install_fail "Only arm64 is supported" "仅支持 arm64"
stage="$(mktemp -d "$TMPDIR/tailbridge.XXXXXX")" || install_fail "Cannot stage binaries" "创建临时目录失败"
unzip -qqjo "$ZIPFILE" "tailscale/bin/*-$ARCH" -d "$stage" || install_fail "Missing binaries" "缺少组件"
for f in "$stage"/*-"$ARCH"; do
	mv "$f" "${f%-$ARCH}" || install_fail "Cannot stage binaries" "准备组件失败"
done
prepare_binaries || install_fail "Could not verify binaries. Use the full ZIP." "无法验证组件，请使用完整包。"

# On older ART builds /proc/PID/comm may be "main" after app_process
# changes argv[0]. Verify the live module dex mapping as well as argv[0].
stop_legacy_clip() {
	local pid rest
	[ -r "$TS_DIR/run/clipboard.pid" ] || return 0
	read -r pid rest < "$TS_DIR/run/clipboard.pid" || return 0
	case "$pid" in ''|*[!0-9]*) return 0 ;; esac
	[ "$pid" -gt 1 ] && [ -r "/proc/$pid/cmdline" ] || return 0
	[ "$(tr -d '\0' < "/proc/$pid/cmdline")" = tailbridge-clip ] || return 0
	grep -Fq " $TS_DIR/clipboard/bridge.dex" "/proc/$pid/maps" || return 0
	kill -TERM "$pid" || [ ! -d "/proc/$pid" ]
}

if [ -d "$TS_DIR" ]; then
	install_msg "- Backup old files" "- 正在备份旧文件"
	PROP_FILE="$(echo "$MODPATH" | sed 's/_update//')/module.prop"
	[ ! -f "$PROP_FILE" ] && PROP_FILE="$MODPATH/module.prop"
	versionCode=$(grep '^versionCode=' "$PROP_FILE" | cut -d= -f2)
	# shellcheck disable=SC2154
	mkdir -p "$TS_DIR/backups"
	backup="$(mktemp -d "$TS_DIR/backups/${versionCode:-unknown}.XXXXXX")" || install_fail "Backup failed" "备份失败"
	# Stop the old generation before moving executables or locks. Never signal
	# a PID unless it still owns the exact module script or native executable.
	if [ -x "$TS_SCRIPTS_DIR/tailscaled.service" ] && [ -d "$TS_DIR/run" ]; then
		(
			exec 9>"$TS_DIR/run/update.lock"
			busybox flock -n 9 9>&9 || exit 1
			"$TS_SCRIPTS_DIR/tailscaled.service" stop 9>&- || exit 1
			if [ -r "$TS_DIR/run/receive.pid" ] && read -r pid < "$TS_DIR/run/receive.pid"; then
				case "$pid" in ''|*[!0-9]*) exit 1 ;; esac
				if [ "$pid" -gt 1 ] && { [ "$(readlink "/proc/$pid/exe")" = "$TS_BIN_DIR/tb-guard" ] ||
					tr '\0' '\n' < "/proc/$pid/cmdline" 2>/dev/null | grep -Fxq "$TS_SCRIPTS_DIR/keepalive.sh"; }; then
					kill -TERM "$pid" || exit 1
				fi
			fi
			exec 6>"$TS_DIR/run/supervisor.lock"
			timeout 10 busybox flock -x 6 6>&6 || exit 1
			exec 8>"$TS_DIR/run/drain.lock"
			timeout 65 busybox flock -x 8 8>&8 || exit 1
			stop_legacy_clip || exit 1
		) || install_fail "Service busy, retry later" "服务忙，请稍后重试"
	fi
	# Upgrade only files shipped in the ZIP. Profile data, private Taildrop
	# queues and unknown user files must survive a module flash.
	for part in app bin scripts settings.sh clipboard module-dir run; do
		p="$TS_DIR/$part"
		[ -e "$p" ] || continue
		mv -- "$p" "$backup/" || install_fail "Backup failed" "备份失败"
	done
fi

mkdir -p "$TS_BIN_DIR"
for name in tailscaled jq ts-bypass tb-guard; do
	cp "$stage/$name" "$TS_BIN_DIR/$name" || install_fail "Cannot install $name" "无法安装 $name"
done

install_msg "- Extracting files..." "- 正在解压文件…"
unzip -qqo "$ZIPFILE" -x 'META-INF/*' 'tailscale/*' -d "$MODPATH"

if [ "$TS_ZH" = 1 ]; then
	sed -i 's/^description=.*/description=在已获取 Root 权限的手机上运行 Tailscale 守护进程，支持通过应用发送文件和桌面集成。/' "$MODPATH/module.prop"
fi

mkdir -p "$TS_DIR" "$TS_SCRIPTS_DIR" "$MODPATH/system/bin/"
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

if [ ! -s "$MODPATH/service.sh" ]; then
	install_fail "error: the boot script did not install correctly." "错误：开机脚本未正确安装。"
fi
if [ ! -x "$MODPATH/service.sh" ]; then
	set_perm "$MODPATH/service.sh" 0 0 0755 "u:object_r:system_file:s0"
fi
if [ ! -x "$MODPATH/service.sh" ]; then
	install_fail "error: the boot script is not executable." "错误：开机脚本不可执行。"
fi

# Managers stage updates under modules_update. Record the final boot path.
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
		install_msg "  This clears app preferences. Then install with:" "  卸载应用会清除应用偏好。之后可执行以下命令安装："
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
${TS_SCRIPTS_DIR}/start.sh 2>&1 &
install_msg "- Before reboot, use /data/adb/tailscale/bin/tailscale." "- 重启前可使用 /data/adb/tailscale/bin/tailscale。"
[ -n "${DEBUG:-}" ] && { set +ue; } || true
